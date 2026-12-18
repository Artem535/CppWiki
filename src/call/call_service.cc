#include "call/call_service.h"

#include <atomic>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <thread>
#include <utility>

namespace cppwiki::call {
namespace {

auto MakeCallId() -> std::string {
  static std::atomic<std::uint64_t> counter{0};
  const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
  return "call-" + std::to_string(tick) + "-" + std::to_string(counter.fetch_add(1));
}

auto IsActive(CallState state) -> bool {
  return state == CallState::kStarting || state == CallState::kRunning;
}

}  // namespace

auto ToString(CallState state) -> std::string_view {
  switch (state) {
    case CallState::kIdle:
      return "idle";
    case CallState::kStarting:
      return "starting";
    case CallState::kRunning:
      return "running";
    case CallState::kStopping:
      return "stopping";
    case CallState::kFailed:
      return "failed";
  }
  return "unknown";
}

// Per-call callback state shared with the engine. The engine may outlive StopCall when a decode
// overruns the stop deadline, so callbacks must not touch the CallService or its handlers after
// Close().
struct CallService::CallContext {
  std::mutex mutex;
  std::condition_variable idle_cv;
  bool accepting = true;
  int in_flight = 0;
  std::string call_id;
  PhraseHandler handler;

  void SetHandler(PhraseHandler next) {
    std::lock_guard lock(mutex);
    handler = std::move(next);
  }

  void Emit(const transcription::TranscribedPhrase& phrase) {
    PhraseHandler active;
    std::string id;
    {
      std::lock_guard lock(mutex);
      if (!accepting || !handler) {
        return;
      }
      active = handler;
      id = call_id;
      ++in_flight;
    }
    try {
      active(id, phrase);
    } catch (...) {
    }
    {
      std::lock_guard lock(mutex);
      --in_flight;
    }
    idle_cv.notify_all();
  }

  // Rejects further phrases and waits for an in-flight handler to return. A phrase handler must
  // not re-enter the call service.
  void Close() {
    std::unique_lock lock(mutex);
    accepting = false;
    idle_cv.wait(lock, [this] { return in_flight == 0; });
    handler = nullptr;
  }
};

CallService::CallService(IAudioCapture& capture, ICallTransport& transport,
                         EngineFactory engine_factory)
    : capture_(capture), transport_(transport), engine_factory_(std::move(engine_factory)) {
  capture_.SetAudioHandler([this](const int16_t* samples, std::size_t count, int rate) {
    HandleCaptureAudio(samples, count, rate);
  });
  capture_.SetErrorHandler([this](const std::string& message) { HandleCaptureError(message); });
}

CallService::~CallService() {
  StopCall(std::chrono::milliseconds(0));
  capture_.SetAudioHandler({});
  capture_.SetErrorHandler({});
}

auto CallService::State() const -> CallState {
  std::lock_guard lock(mutex_);
  return state_;
}

auto CallService::CallId() const -> std::string {
  std::lock_guard lock(mutex_);
  return call_id_;
}

void CallService::SetPhraseHandler(PhraseHandler handler) {
  std::shared_ptr<CallContext> context;
  {
    std::lock_guard lock(mutex_);
    phrase_handler_ = handler;
    context = context_;
  }
  if (context) {
    context->SetHandler(std::move(handler));
  }
}

void CallService::SetStateHandler(StateHandler handler) {
  std::lock_guard lock(mutex_);
  state_handler_ = std::move(handler);
}

auto CallService::StartCall(CallConfig config, std::string* error) -> bool {
  std::lock_guard transition(transition_mutex_);
  const auto fail = [error](std::string message) {
    if (error != nullptr) {
      *error = std::move(message);
    }
    return false;
  };

  if (config.format.channels != 1) {
    return fail("Only mono call audio is supported.");
  }
  if (config.format.sample_rate <= 0) {
    return fail("The call audio sample rate must be positive.");
  }
  if (config.url.empty()) {
    return fail("The call server URL is empty.");
  }
  if (config.token.empty()) {
    return fail("The call token is empty.");
  }
  if (config.stop_deadline < std::chrono::milliseconds::zero()) {
    config.stop_deadline = std::chrono::milliseconds::zero();
  }

  auto context = std::make_shared<CallContext>();
  {
    std::lock_guard lock(mutex_);
    if (state_ != CallState::kIdle) {
      return fail("A call is already active.");
    }
    state_ = CallState::kStarting;
    call_id_ = config.call_id.empty() ? MakeCallId() : std::move(config.call_id);
    host_track_id_.clear();
    host_display_name_ = config.host_name.empty() ? "Host" : config.host_name;
    participant_tracks_.clear();
    track_generation_ = 0;
    context->call_id = call_id_;
    context->handler = phrase_handler_;
    context_ = context;
  }

  // From here on a failure must return the service to idle and stop any engine already created.
  transcription::EngineCallbacks callbacks;
  callbacks.on_phrase = [context](const transcription::TranscribedPhrase& phrase) {
    context->Emit(phrase);
  };
  callbacks.on_delayed = [](bool delayed) { (void)delayed; };

  std::string engine_error;
  std::shared_ptr<transcription::TranscriptionEngine> engine;
  try {
    if (engine_factory_) {
      engine = engine_factory_(std::move(callbacks), &engine_error);
    }
  } catch (const std::exception& exception) {
    engine_error = exception.what();
  } catch (...) {
    engine_error = "Unknown error while loading the speech model.";
  }
  if (!engine) {
    context->Close();
    std::lock_guard lock(mutex_);
    context_.reset();
    state_ = CallState::kIdle;
    return fail(engine_error.empty() ? "Failed to load the speech model." : engine_error);
  }

  std::string host_id;
  {
    std::lock_guard lock(mutex_);
    host_id = "host#" + std::to_string(++track_generation_);
    host_track_id_ = host_id;
    engine_ = engine;
  }
  try {
    engine->addTrack(
        transcription::TrackInfo{host_id, transcription::TrackRole::Host, host_display_name_}, 0);
  } catch (...) {
    {
      std::lock_guard lock(mutex_);
      host_track_id_.clear();
      engine_.reset();
      context_.reset();
      state_ = CallState::kIdle;
    }
    context->Close();
    try {
      engine->stop(std::chrono::milliseconds(0));
    } catch (...) {
    }
    return fail("The host voice track could not be created.");
  }

  {
    std::lock_guard lock(mutex_);
    start_time_ = std::chrono::steady_clock::now();
  }

  std::string capture_error;
  bool capture_started = false;
  try {
    capture_started = capture_.Start(config.input_device, config.format, &capture_error);
  } catch (const std::exception& exception) {
    capture_error = exception.what();
  } catch (...) {
    capture_error = "The audio input device could not be opened.";
  }
  if (!capture_started) {
    context->Close();
    {
      std::lock_guard lock(mutex_);
      host_track_id_.clear();
      engine_.reset();
      context_.reset();
      state_ = CallState::kIdle;
    }
    try {
      engine->stop(std::chrono::milliseconds(0));
    } catch (...) {
    }
    return fail(capture_error.empty() ? "The audio input device could not be opened."
                                      : capture_error);
  }

  std::string join_error;
  bool joined = false;
  try {
    joined = transport_.Join(config.url, config.token, config.format,
                             static_cast<ICallTransportListener*>(this), &join_error);
  } catch (const std::exception& exception) {
    join_error = exception.what();
  } catch (...) {
    join_error = "Failed to connect to the call server.";
  }
  if (!joined) {
    capture_.Stop();
    try {
      transport_.Leave();
    } catch (...) {
    }
    context->Close();
    {
      std::lock_guard lock(mutex_);
      host_track_id_.clear();
      participant_tracks_.clear();
      engine_.reset();
      context_.reset();
      state_ = CallState::kIdle;
    }
    try {
      engine->stop(std::chrono::milliseconds(0));
    } catch (...) {
    }
    return fail(join_error.empty() ? "Failed to connect to the call server." : join_error);
  }

  ChangeState(CallState::kRunning, {});
  return true;
}

void CallService::StopCall(std::chrono::milliseconds deadline) {
  std::lock_guard transition(transition_mutex_);
  {
    std::lock_guard lock(mutex_);
    if (state_ == CallState::kIdle) {
      return;
    }
    state_ = CallState::kStopping;
  }
  if (deadline < std::chrono::milliseconds::zero()) {
    deadline = std::chrono::milliseconds::zero();
  }
  const auto stop_started = std::chrono::steady_clock::now();

  capture_.Stop();
  try {
    transport_.Leave();
  } catch (...) {
  }

  std::shared_ptr<transcription::TranscriptionEngine> engine;
  std::shared_ptr<CallContext> context;
  {
    std::lock_guard lock(mutex_);
    engine = std::move(engine_);
    context = std::move(context_);
    host_track_id_.clear();
    participant_tracks_.clear();
  }

  if (engine) {
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - stop_started);
    auto remaining = deadline - elapsed;
    if (remaining < std::chrono::milliseconds::zero()) {
      remaining = std::chrono::milliseconds::zero();
    }

    struct Completion {
      std::mutex mutex;
      std::condition_variable cv;
      bool done = false;
    };
    auto completion = std::make_shared<Completion>();
    std::thread stopper([engine, remaining, completion]() {
      try {
        engine->stop(remaining);
      } catch (...) {
      }
      {
        std::lock_guard lock(completion->mutex);
        completion->done = true;
      }
      completion->cv.notify_all();
    });
    bool finished = false;
    {
      std::unique_lock lock(completion->mutex);
      finished = completion->cv.wait_for(lock, remaining, [&] { return completion->done; });
    }
    if (finished) {
      stopper.join();
    } else {
      // An overrunning decode keeps the engine alive through its shared_ptr; its callbacks see
      // the closed context and can never touch this service or a plugin again.
      stopper.detach();
    }
  }
  if (context) {
    context->Close();
  }
  ChangeState(CallState::kIdle, {});
}

void CallService::HandleCaptureAudio(const int16_t* samples, std::size_t count, int rate) {
  std::shared_ptr<transcription::TranscriptionEngine> engine;
  std::string host_id;
  {
    std::lock_guard lock(mutex_);
    if (state_ != CallState::kStarting && state_ != CallState::kRunning) {
      return;
    }
    engine = engine_;
    host_id = host_track_id_;
  }
  if (engine && !host_id.empty()) {
    engine->pushAudio(host_id, samples, count, rate);
  }
  try {
    (void)transport_.SendLocalAudio(samples, count, rate);
  } catch (...) {
  }
}

void CallService::HandleCaptureError(const std::string& message) {
  CallState state;
  {
    std::lock_guard lock(mutex_);
    state = state_;
  }
  // An error while starting is reported synchronously by StartCall; only a device lost during a
  // running call changes the state here. StopCall later releases the transport and engine.
  if (state == CallState::kRunning) {
    ChangeState(CallState::kFailed, message.empty() ? "The audio input device was lost." : message);
  }
}

void CallService::OnParticipantJoined(const ParticipantInfo& participant) {
  if (participant.id.empty()) {
    return;
  }
  std::shared_ptr<transcription::TranscriptionEngine> engine;
  std::string engine_id;
  std::chrono::steady_clock::time_point start_time;
  {
    std::lock_guard lock(mutex_);
    if (!IsActive(state_) || !engine_) {
      return;
    }
    if (participant_tracks_.contains(participant.id)) {
      return;
    }
    engine_id = participant.id + "#" + std::to_string(++track_generation_);
    participant_tracks_.emplace(participant.id, engine_id);
    engine = engine_;
    start_time = start_time_;
  }
  try {
    engine->addTrack(transcription::TrackInfo{engine_id, transcription::TrackRole::Participant,
                                              participant.display_name},
                     std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::steady_clock::now() - start_time)
                         .count());
  } catch (...) {
    std::lock_guard lock(mutex_);
    const auto found = participant_tracks_.find(participant.id);
    if (found != participant_tracks_.end() && found->second == engine_id) {
      participant_tracks_.erase(found);
    }
  }
}

void CallService::OnParticipantLeft(std::string_view participant_id) {
  std::shared_ptr<transcription::TranscriptionEngine> engine;
  std::string engine_id;
  {
    std::lock_guard lock(mutex_);
    const auto found = participant_tracks_.find(std::string(participant_id));
    if (found == participant_tracks_.end()) {
      return;
    }
    engine_id = found->second;
    participant_tracks_.erase(found);
    engine = engine_;
  }
  if (engine) {
    engine->removeTrack(engine_id);
  }
}

void CallService::OnParticipantAudio(std::string_view participant_id, const int16_t* samples,
                                     std::size_t count, int sample_rate) {
  std::shared_ptr<transcription::TranscriptionEngine> engine;
  std::string engine_id;
  {
    std::lock_guard lock(mutex_);
    if (!IsActive(state_) || !engine_) {
      return;
    }
    const auto found = participant_tracks_.find(std::string(participant_id));
    if (found == participant_tracks_.end()) {
      return;
    }
    engine_id = found->second;
    engine = engine_;
  }
  if (engine) {
    engine->pushAudio(engine_id, samples, count, sample_rate);
  }
}

void CallService::OnParticipantTrackChanged(std::string_view participant_id) {
  std::shared_ptr<transcription::TranscriptionEngine> engine;
  std::string engine_id;
  std::chrono::steady_clock::time_point start_time;
  {
    std::lock_guard lock(mutex_);
    if (!IsActive(state_) || !engine_) {
      return;
    }
    const auto found = participant_tracks_.find(std::string(participant_id));
    if (found == participant_tracks_.end()) {
      return;
    }
    engine_id = found->second;
    engine = engine_;
    start_time = start_time_;
  }
  if (engine) {
    engine->resetTrack(engine_id, std::chrono::duration_cast<std::chrono::milliseconds>(
                                      std::chrono::steady_clock::now() - start_time)
                                      .count());
  }
}

void CallService::OnConnectionLost(const std::string& reason) {
  FailCall(reason.empty() ? "The call connection was lost." : reason);
}

void CallService::OnTransportError(const std::string& reason) {
  FailCall(reason.empty() ? "The call transport failed." : reason);
}

void CallService::FailCall(const std::string& reason) {
  CallState state;
  {
    std::lock_guard lock(mutex_);
    state = state_;
  }
  if (IsActive(state)) {
    ChangeState(CallState::kFailed, reason);
  }
}

void CallService::ChangeState(CallState state, std::string reason) {
  StateHandler handler;
  std::string call_id;
  {
    std::lock_guard lock(mutex_);
    state_ = state;
    handler = state_handler_;
    call_id = call_id_;
  }
  if (handler) {
    try {
      handler(call_id, state, reason);
    } catch (...) {
    }
  }
}

}  // namespace cppwiki::call
