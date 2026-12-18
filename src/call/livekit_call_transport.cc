#include "call/livekit_call_transport.h"

#include <livekit/livekit.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "call/audio_chunker.h"
#include "call/audio_utils.h"

namespace cppwiki::call {
namespace {

// LiveKit is a process-wide runtime: initialize the first transport and shut it down with the
// last one, while never tearing it down from under another transport.
class LiveKitRuntime {
 public:
  LiveKitRuntime() {
    std::lock_guard lock(Mutex());
    if (References()++ == 0) {
      (void)livekit::initialize(livekit::LogLevel::Warn);
    }
  }
  ~LiveKitRuntime() {
    std::lock_guard lock(Mutex());
    if (--References() == 0) {
      livekit::shutdown();
    }
  }
  LiveKitRuntime(const LiveKitRuntime&) = delete;
  auto operator=(const LiveKitRuntime&) -> LiveKitRuntime& = delete;

 private:
  static auto Mutex() -> std::mutex& {
    static std::mutex mutex;
    return mutex;
  }
  static auto References() -> int& {
    static int references = 0;
    return references;
  }
};

class RemoteAudioReader final {
 public:
  using HandledFrame = std::function<void(const int16_t*, std::size_t, int)>;

  RemoteAudioReader(std::shared_ptr<livekit::Track> track, HandledFrame handler)
      : handler_(std::move(handler)) {
    livekit::AudioStream::Options options;
    options.capacity = 2;
    stream_ = livekit::AudioStream::fromTrack(track, options);
  }

  ~RemoteAudioReader() {
    Stop();
  }

  RemoteAudioReader(const RemoteAudioReader&) = delete;
  auto operator=(const RemoteAudioReader&) -> RemoteAudioReader& = delete;

  [[nodiscard]] auto Started() const -> bool {
    return stream_ != nullptr;
  }

  void Start() {
    if (stream_ == nullptr || running_.load()) {
      return;
    }
    running_.store(true);
    thread_ = std::thread(&RemoteAudioReader::Run, this);
  }

  void Stop() {
    running_.store(false);
    if (stream_) {
      stream_->close();
    }
    if (thread_.joinable()) {
      thread_.join();
    }
    stream_.reset();
  }

 private:
  void Run() {
    livekit::AudioFrameEvent event;
    std::vector<int16_t> mono;
    while (running_.load()) {
      if (!stream_->read(event)) {
        break;
      }
      const auto& frame = event.frame;
      const int channels = frame.numChannels();
      if (channels <= 0) {
        continue;
      }
      const auto& samples = frame.data();
      const auto frames = samples.size() / static_cast<std::size_t>(channels);
      if (frames == 0 || !handler_) {
        continue;
      }
      if (channels == 1) {
        handler_(samples.data(), frames, frame.sampleRate());
      } else {
        DownmixToMono(samples.data(), frames, channels, mono);
        handler_(mono.data(), mono.size(), frame.sampleRate());
      }
    }
  }

  std::shared_ptr<livekit::AudioStream> stream_;
  HandledFrame handler_;
  std::thread thread_;
  std::atomic<bool> running_{false};
};

}  // namespace

class LiveKitCallTransport::Impl {
 public:
  Impl() = default;
  ~Impl() {
    Leave();
  }

  class Delegate;

  struct ListenerSlot {
    std::mutex mutex;
    ICallTransportListener* listener = nullptr;

    void Set(ICallTransportListener* next) {
      std::lock_guard lock(mutex);
      listener = next;
    }

    [[nodiscard]] auto Get() -> ICallTransportListener* {
      std::lock_guard lock(mutex);
      return listener;
    }
  };

  struct ParticipantMedia {
    std::string sid;
    std::string display_name;
    std::unique_ptr<RemoteAudioReader> reader;
  };

  auto Join(std::string_view url, std::string_view token, AudioFormat format,
            ICallTransportListener* listener, std::string* error) -> bool;
  void Leave();
  auto SendLocalAudio(const int16_t* samples, std::size_t count, int sample_rate) -> bool;

  void HandleAudioTrack(const livekit::RemoteParticipant& participant,
                        const livekit::RemoteTrackPublication& publication,
                        const std::shared_ptr<livekit::Track>& track);
  void HandleTrackRemoved(std::string_view participant_id, std::string_view sid);
  void HandleParticipantDisconnected(std::string_view participant_id);
  void HandleReconnected();
  void HandleDisconnected();

 private:
  void Teardown();

  LiveKitRuntime runtime_guard_;
  std::mutex lifecycle_mutex_;
  std::mutex audio_mutex_;
  std::shared_ptr<ListenerSlot> listener_slot_ = std::make_shared<ListenerSlot>();
  std::unique_ptr<livekit::Room> room_;
  std::unique_ptr<Delegate> delegate_;
  std::shared_ptr<livekit::AudioSource> audio_source_;
  std::shared_ptr<livekit::LocalAudioTrack> audio_track_;
  std::unique_ptr<AudioChunker> chunker_;
  int sample_rate_ = 0;
  bool joined_ = false;
  // Delegate callbacks are serialized by Delegate and by Teardown's invalidate + wait.
  std::map<std::string, std::unique_ptr<ParticipantMedia>> participants_;
};

class LiveKitCallTransport::Impl::Delegate final : public livekit::RoomDelegate {
 public:
  Delegate(Impl& target, livekit::Room& room) : target_(&target), room_(&room) {}

  void Invalidate() {
    std::lock_guard lock(mutex_);
    target_ = nullptr;
  }

  void onTrackSubscribed(livekit::Room& room, const livekit::TrackSubscribedEvent& event) override {
    if (event.participant == nullptr || event.publication == nullptr || !event.track ||
        event.publication->kind() != livekit::TrackKind::KIND_AUDIO) {
      return;
    }
    Dispatch(room, [&](Impl& target) {
      target.HandleAudioTrack(*event.participant, *event.publication, event.track);
    });
  }

  void onTrackUnsubscribed(livekit::Room& room,
                           const livekit::TrackUnsubscribedEvent& event) override {
    if (event.participant == nullptr || event.publication == nullptr ||
        event.publication->kind() != livekit::TrackKind::KIND_AUDIO) {
      return;
    }
    const auto participant_id = event.participant->identity();
    const auto sid = event.publication->sid();
    Dispatch(room, [&](Impl& target) { target.HandleTrackRemoved(participant_id, sid); });
  }

  void onTrackUnpublished(livekit::Room& room,
                          const livekit::TrackUnpublishedEvent& event) override {
    if (event.participant == nullptr || event.publication == nullptr ||
        event.publication->kind() != livekit::TrackKind::KIND_AUDIO) {
      return;
    }
    const auto participant_id = event.participant->identity();
    const auto sid = event.publication->sid();
    Dispatch(room, [&](Impl& target) { target.HandleTrackRemoved(participant_id, sid); });
  }

  void onParticipantDisconnected(livekit::Room& room,
                                 const livekit::ParticipantDisconnectedEvent& event) override {
    if (event.participant == nullptr) {
      return;
    }
    const auto participant_id = event.participant->identity();
    Dispatch(room, [&](Impl& target) { target.HandleParticipantDisconnected(participant_id); });
  }

  void onDisconnected(livekit::Room& room, const livekit::DisconnectedEvent& event) override {
    (void)event;
    Dispatch(room, [](Impl& target) { target.HandleDisconnected(); });
  }

  void onReconnected(livekit::Room& room, const livekit::ReconnectedEvent& event) override {
    (void)event;
    Dispatch(room, [](Impl& target) { target.HandleReconnected(); });
  }

 private:
  template <typename Fn>
  void Dispatch(livekit::Room& room, Fn&& fn) {
    std::lock_guard lock(mutex_);
    if (target_ != nullptr && room_ == &room) {
      fn(*target_);
    }
  }

  std::mutex mutex_;
  Impl* target_;
  livekit::Room* room_;
};

auto LiveKitCallTransport::Impl::Join(std::string_view url, std::string_view token,
                                      AudioFormat format, ICallTransportListener* listener,
                                      std::string* error) -> bool {
  std::lock_guard lifecycle(lifecycle_mutex_);
  if (room_ != nullptr) {
    if (error != nullptr) {
      *error = "The call transport is already joined.";
    }
    return false;
  }
  if (listener == nullptr) {
    if (error != nullptr) {
      *error = "The call listener is missing.";
    }
    return false;
  }
  if (format.channels != 1 || format.sample_rate <= 0) {
    if (error != nullptr) {
      *error = "The call transport only supports mono audio.";
    }
    return false;
  }

  listener_slot_->Set(listener);
  try {
    audio_source_ = std::make_shared<livekit::AudioSource>(format.sample_rate, 1, 0);
    std::lock_guard lock(audio_mutex_);
    chunker_ = std::make_unique<AudioChunker>(
        static_cast<std::size_t>(std::max(1, format.sample_rate / 100)), 1);
    sample_rate_ = format.sample_rate;
    joined_ = false;
  } catch (...) {
    listener_slot_->Set(nullptr);
    audio_source_.reset();
    chunker_.reset();
    sample_rate_ = 0;
    if (error != nullptr) {
      *error = "The call audio source could not be created.";
    }
    return false;
  }

  try {
    room_ = std::make_unique<livekit::Room>();
    delegate_ = std::make_unique<Delegate>(*this, *room_);
    room_->setDelegate(delegate_.get());
  } catch (...) {
    Teardown();
    if (error != nullptr) {
      *error = "The call transport could not be created.";
    }
    return false;
  }

  livekit::RoomOptions options;
  options.auto_subscribe = true;
  options.dynacast = false;
  options.join_retries = 0;
  options.connect_timeout = std::chrono::seconds(5);
  bool connected = false;
  try {
    connected = room_->connect(std::string(url), std::string(token), options);
  } catch (const std::exception&) {
    // URL, token and SDK exception text can contain credentials: never echo them.
    connected = false;
  } catch (...) {
    connected = false;
  }
  if (!connected) {
    Teardown();
    if (error != nullptr) {
      *error = "Failed to connect to the call server.";
    }
    return false;
  }

  try {
    auto local_participant = room_->localParticipant().lock();
    if (!local_participant) {
      throw std::runtime_error("no local participant");
    }
    audio_track_ = livekit::LocalAudioTrack::createLocalAudioTrack("mic", audio_source_);
    livekit::TrackPublishOptions publish_options;
    publish_options.source = livekit::TrackSource::SOURCE_MICROPHONE;
    publish_options.dtx = false;
    publish_options.simulcast = false;
    local_participant->publishTrack(audio_track_, publish_options);
  } catch (const std::exception&) {
    Teardown();
    if (error != nullptr) {
      *error = "Failed to publish the microphone audio.";
    }
    return false;
  } catch (...) {
    Teardown();
    if (error != nullptr) {
      *error = "Failed to publish the microphone audio.";
    }
    return false;
  }

  {
    std::lock_guard lock(audio_mutex_);
    joined_ = true;
  }
  return true;
}

void LiveKitCallTransport::Impl::Leave() {
  std::lock_guard lifecycle(lifecycle_mutex_);
  Teardown();
}

void LiveKitCallTransport::Impl::Teardown() {
  if (delegate_) {
    delegate_->Invalidate();
  }
  listener_slot_->Set(nullptr);
  if (room_) {
    room_->setDelegate(nullptr);
  }
  for (auto& [id, media] : participants_) {
    (void)id;
    if (media && media->reader) {
      media->reader->Stop();
    }
  }
  participants_.clear();

  {
    std::lock_guard lock(audio_mutex_);
    joined_ = false;
    chunker_.reset();
    sample_rate_ = 0;
  }
  if (room_ && audio_track_) {
    if (auto local_participant = room_->localParticipant().lock()) {
      try {
        local_participant->unpublishTrack(audio_track_->sid());
      } catch (...) {
      }
    }
  }
  audio_track_.reset();
  if (room_) {
    try {
      room_->disconnect();
    } catch (...) {
    }
  }
  audio_source_.reset();
  room_.reset();
  delegate_.reset();
}

auto LiveKitCallTransport::Impl::SendLocalAudio(const int16_t* samples, std::size_t count,
                                                int sample_rate) -> bool {
  if (samples == nullptr || count == 0) {
    return false;
  }
  std::lock_guard lock(audio_mutex_);
  if (!joined_ || !audio_source_ || !chunker_ || sample_rate != sample_rate_) {
    return false;
  }
  try {
    const std::vector<int16_t> input(samples, samples + count);
    const auto frames = chunker_->Push(input);
    for (const auto& frame_samples : frames) {
      auto frame =
          livekit::AudioFrame::create(sample_rate, 1, static_cast<int>(frame_samples.size()));
      std::copy(frame_samples.begin(), frame_samples.end(), frame.data().begin());
      audio_source_->captureFrame(frame);
    }
  } catch (...) {
    return false;
  }
  return true;
}

void LiveKitCallTransport::Impl::HandleAudioTrack(
    const livekit::RemoteParticipant& participant,
    const livekit::RemoteTrackPublication& publication,
    const std::shared_ptr<livekit::Track>& track) {
  const auto participant_id = participant.identity();
  if (participant_id.empty() || !track) {
    return;
  }
  const auto sid = publication.sid();
  const auto display_name = participant.name().empty() ? participant_id : participant.name();

  auto make_reader = [this, participant_id, track]() {
    return std::make_unique<RemoteAudioReader>(
        track, [slot = listener_slot_, participant_id](const int16_t* samples, std::size_t count,
                                                       int sample_rate) {
          if (auto* listener = slot->Get()) {
            listener->OnParticipantAudio(participant_id, samples, count, sample_rate);
          }
        });
  };

  const auto existing = participants_.find(participant_id);
  if (existing != participants_.end()) {
    if (existing->second->sid == sid) {
      return;
    }
    std::unique_ptr<RemoteAudioReader> replacement;
    try {
      replacement = make_reader();
    } catch (...) {
      return;
    }
    if (!replacement || !replacement->Started()) {
      return;
    }
    if (existing->second->reader) {
      existing->second->reader->Stop();
    }
    existing->second->sid = sid;
    existing->second->display_name = display_name;
    if (auto* listener = listener_slot_->Get()) {
      listener->OnParticipantTrackChanged(participant_id);
    }
    replacement->Start();
    existing->second->reader = std::move(replacement);
    return;
  }

  std::unique_ptr<RemoteAudioReader> reader;
  try {
    reader = make_reader();
  } catch (...) {
    return;
  }
  if (!reader || !reader->Started()) {
    return;
  }
  if (auto* listener = listener_slot_->Get()) {
    listener->OnParticipantJoined(ParticipantInfo{participant_id, display_name});
  } else {
    return;
  }
  reader->Start();
  participants_.emplace(participant_id, std::make_unique<ParticipantMedia>(ParticipantMedia{
                                            sid, display_name, std::move(reader)}));
}

void LiveKitCallTransport::Impl::HandleTrackRemoved(std::string_view participant_id,
                                                    std::string_view sid) {
  const auto found = participants_.find(std::string(participant_id));
  if (found == participants_.end() || found->second->sid != sid) {
    return;
  }
  if (found->second->reader) {
    found->second->reader->Stop();
  }
  participants_.erase(found);
  if (auto* listener = listener_slot_->Get()) {
    listener->OnParticipantLeft(participant_id);
  }
}

void LiveKitCallTransport::Impl::HandleParticipantDisconnected(std::string_view participant_id) {
  const auto found = participants_.find(std::string(participant_id));
  if (found == participants_.end()) {
    return;
  }
  if (found->second->reader) {
    found->second->reader->Stop();
  }
  participants_.erase(found);
  if (auto* listener = listener_slot_->Get()) {
    listener->OnParticipantLeft(participant_id);
  }
}

void LiveKitCallTransport::Impl::HandleReconnected() {
  if (auto* listener = listener_slot_->Get()) {
    for (const auto& [id, media] : participants_) {
      (void)media;
      listener->OnParticipantTrackChanged(id);
    }
  }
}

void LiveKitCallTransport::Impl::HandleDisconnected() {
  if (auto* listener = listener_slot_->Get()) {
    listener->OnConnectionLost("The call connection was lost.");
  }
}

LiveKitCallTransport::LiveKitCallTransport() : impl_(std::make_unique<Impl>()) {}

LiveKitCallTransport::~LiveKitCallTransport() = default;

auto LiveKitCallTransport::Join(std::string_view url, std::string_view token, AudioFormat format,
                                ICallTransportListener* listener, std::string* error) -> bool {
  return impl_->Join(url, token, format, listener, error);
}

void LiveKitCallTransport::Leave() {
  impl_->Leave();
}

auto LiveKitCallTransport::SendLocalAudio(const int16_t* samples, std::size_t count,
                                          int sample_rate) -> bool {
  return impl_->SendLocalAudio(samples, count, sample_rate);
}

}  // namespace cppwiki::call
