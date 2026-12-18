#include "call/call_service.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "call/audio_chunker.h"
#include "fake_call_backends.h"
#include "transcription/transcription_test_support.h"

namespace {

namespace call = cppwiki::call;
namespace transcription = cppwiki::transcription;
using call::testing::FakeCapture;
using call::testing::FakeTransport;
using transcription::testing::concat;
using transcription::testing::silence;
using transcription::testing::speech;
using transcription::testing::waitFor;

void Require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

struct CollectedPhrases {
  std::mutex mutex;
  std::vector<transcription::TranscribedPhrase> phrases;
  std::vector<std::string> call_ids;
  std::vector<std::thread::id> threads;

  void Add(const std::string& call_id, const transcription::TranscribedPhrase& phrase) {
    std::lock_guard lock(mutex);
    phrases.push_back(phrase);
    call_ids.push_back(call_id);
    threads.push_back(std::this_thread::get_id());
  }

  auto Count() -> std::size_t {
    std::lock_guard lock(mutex);
    return phrases.size();
  }
};

auto MakeEngineFactory(transcription::testing::FakeRecognizer::Handler handler = {})
    -> call::CallService::EngineFactory {
  return [handler = std::move(handler)](transcription::EngineCallbacks callbacks,
                                        std::string* error) mutable {
    (void)error;
    auto recognizer = std::make_shared<transcription::testing::FakeRecognizer>(handler);
    transcription::TranscriptionEngine::VadFactory vad_factory = [] {
      return std::make_unique<transcription::testing::FakeVad>();
    };
    return std::make_shared<transcription::TranscriptionEngine>(
        std::move(vad_factory), std::move(recognizer), std::move(callbacks));
  };
}

auto MakeConfig(std::string call_id = "call-1") -> call::CallConfig {
  call::CallConfig config;
  config.url = "wss://call.example.test";
  config.token = "test-token";
  config.input_device = "mic-1";
  config.host_name = "Dana";
  config.call_id = std::move(call_id);
  config.stop_deadline = std::chrono::seconds(2);
  return config;
}

void TestAudioChunkerEmitsFixedFramesAndResets() {
  call::AudioChunker chunker(480, 1);
  const std::vector<int16_t> input(1000, 7);
  const auto frames = chunker.Push(input);
  Require(frames.size() == 2, "1000 samples should yield two 480-sample frames");
  Require(frames[0].size() == 480 && frames[1].size() == 480, "frames should be 10 ms");
  chunker.Reset();
  const auto after_reset = chunker.Push(std::vector<int16_t>(480, 1));
  Require(after_reset.size() == 1, "reset should discard the partial remainder");
}

void TestTwoTracksProduceTimestampedPhrasesWithRoles() {
  FakeCapture capture;
  FakeTransport transport;
  CollectedPhrases collected;
  call::CallService service(capture, transport, MakeEngineFactory());
  service.SetPhraseHandler(
      [&](const std::string& call_id, const transcription::TranscribedPhrase& phrase) {
        collected.Add(call_id, phrase);
      });

  std::string error;
  Require(service.StartCall(MakeConfig(), &error), "StartCall should succeed: " + error);
  Require(service.State() == call::CallState::kRunning, "service should be running");
  Require(capture.started && capture.device == "mic-1",
          "capture should open the configured device");
  Require(transport.joined && transport.join_url == "wss://call.example.test",
          "transport should join the configured room");

  const auto main_thread = std::this_thread::get_id();
  capture.EmitAudio(concat({speech(400), silence(500), speech(400), silence(500)}));
  transport.EmitParticipantJoined(call::ParticipantInfo{"p1", "Alice"});
  transport.EmitParticipantAudio("p1", speech(400));
  Require(transport.sent_samples > 0, "local audio should be published to the transport");

  service.StopCall(std::chrono::seconds(2));
  Require(service.State() == call::CallState::kIdle, "service should be idle after stop");
  Require(!capture.started && !transport.joined, "stop should release capture and transport");
  Require(capture.stops >= 1 && transport.leaves == 1, "stop should stop each backend once");

  Require(collected.Count() == 3,
          "two host phrases and one participant phrase should be flushed on stop");
  std::lock_guard lock(collected.mutex);
  bool host_seen = false;
  bool participant_seen = false;
  std::map<std::string, int64_t> last_start_by_track;
  for (std::size_t i = 0; i < collected.phrases.size(); ++i) {
    const auto& phrase = collected.phrases[i];
    Require(collected.call_ids[i] == "call-1", "phrase should carry the call id");
    Require(collected.threads[i] != main_thread,
            "phrase callbacks must not run on the caller thread");
    Require(phrase.start_ms >= 0 && phrase.end_ms >= phrase.start_ms,
            "phrase timestamps should be non-negative and ordered");
    const auto previous = last_start_by_track.find(phrase.track_id);
    if (previous != last_start_by_track.end()) {
      Require(phrase.start_ms >= previous->second,
              "phrases of one track should have monotonic start times");
      previous->second = phrase.start_ms;
    } else {
      last_start_by_track.emplace(phrase.track_id, phrase.start_ms);
    }
    if (phrase.role == transcription::TrackRole::Host) {
      host_seen = true;
      Require(phrase.speaker_name == "Dana", "host phrase should carry the host name");
    } else {
      participant_seen = true;
      Require(phrase.speaker_name == "Alice", "participant phrase should carry its name");
    }
  }
  Require(host_seen && participant_seen, "both host and participant tracks should be transcribed");
}

void TestSecondStartIsRejectedUntilStop() {
  FakeCapture capture;
  FakeTransport transport;
  call::CallService service(capture, transport, MakeEngineFactory());
  std::string error;
  Require(service.StartCall(MakeConfig(), &error), "first StartCall should succeed");
  Require(!service.StartCall(MakeConfig(), &error), "second StartCall must be rejected");
  Require(error.find("already active") != std::string::npos, "error should explain the rejection");
  Require(service.State() == call::CallState::kRunning, "the running call must be unaffected");
  Require(capture.starts == 1 && transport.joins == 1, "no second backend should be opened");
  service.StopCall(std::chrono::seconds(2));
  Require(service.State() == call::CallState::kIdle, "service should be idle after stop");
  Require(service.StartCall(MakeConfig("call-2"), &error), "a new call should start after stop");
  service.StopCall(std::chrono::seconds(2));
}

void TestStartFailuresRollBack() {
  {
    FakeCapture capture;
    FakeTransport transport;
    call::CallService service(capture, transport, MakeEngineFactory());
    capture.fail_start = true;
    std::string error;
    Require(!service.StartCall(MakeConfig(), &error), "capture failure should fail the start");
    Require(error.find("Fake microphone") != std::string::npos, "the capture error should surface");
    Require(service.State() == call::CallState::kIdle,
            "a failed start should leave the service idle");
    Require(!transport.joined && transport.joins == 0, "transport must not join without capture");
  }
  {
    FakeCapture capture;
    FakeTransport transport;
    call::CallService service(capture, transport, MakeEngineFactory());
    transport.fail_join = true;
    std::string error;
    Require(!service.StartCall(MakeConfig(), &error), "transport failure should fail the start");
    Require(error.find("Fake join") != std::string::npos, "the join error should surface");
    Require(service.State() == call::CallState::kIdle,
            "a failed start should leave the service idle");
    Require(!capture.started, "capture must be released after a failed join");
    Require(transport.leaves >= 1, "a failed join should be cleaned up");
  }
}

void TestDeviceLossFailsTheCallAndStopsCleanly() {
  FakeCapture capture;
  FakeTransport transport;
  call::CallService service(capture, transport, MakeEngineFactory());
  std::vector<call::CallState> states;
  service.SetStateHandler([&](const std::string&, call::CallState state, const std::string&) {
    states.push_back(state);
  });

  std::string error;
  Require(service.StartCall(MakeConfig(), &error), "StartCall should succeed");
  capture.EmitError("The audio input device failed.");
  Require(service.State() == call::CallState::kFailed, "device loss should fail the call");
  Require(!states.empty() && states.back() == call::CallState::kFailed,
          "the state handler should observe the failure");
  Require(!service.StartCall(MakeConfig(), &error),
          "a failed call must still reject a second start");

  service.StopCall(std::chrono::seconds(2));
  Require(service.State() == call::CallState::kIdle, "stop should clean up a failed call");
  Require(!capture.started && !transport.joined, "stop should release both backends");
}

void TestStopHonorsDeadlineWithABlockingRecognizer() {
  FakeCapture capture;
  FakeTransport transport;
  std::mutex release_mutex;
  std::condition_variable release_cv;
  bool released = false;
  std::atomic<bool> entered{false};
  std::atomic<bool> recognizer_returned{false};

  const auto engine_factory = MakeEngineFactory([&](int, std::size_t) {
    entered.store(true);
    std::unique_lock lock(release_mutex);
    release_cv.wait(lock, [&] { return released; });
    recognizer_returned.store(true);
    return std::string("late phrase");
  });
  call::CallService service(capture, transport, engine_factory);
  std::string error;
  Require(service.StartCall(MakeConfig(), &error), "StartCall should succeed");
  capture.EmitAudio(concat({speech(400), silence(400)}));
  Require(waitFor([&] { return entered.load(); }), "the recogniser should start decoding");

  const auto started = std::chrono::steady_clock::now();
  service.StopCall(std::chrono::milliseconds(50));
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now() - started);
  Require(elapsed < std::chrono::milliseconds(1000),
          "StopCall must not wait for an overrunning recogniser");
  Require(service.State() == call::CallState::kIdle,
          "an overrunning decode must not keep the service stopping");
  Require(!capture.started && !transport.joined,
          "devices must be released before the deadline ends");

  {
    std::lock_guard lock(release_mutex);
    released = true;
  }
  release_cv.notify_all();
  Require(waitFor([&] { return recognizer_returned.load(); }),
          "the released recogniser should finish");
  // Give the detached engine drain a moment to exit before the process ends.
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
}

void TestTransportLossFailsTheCall() {
  FakeCapture capture;
  FakeTransport transport;
  call::CallService service(capture, transport, MakeEngineFactory());
  std::string error;
  Require(service.StartCall(MakeConfig(), &error), "StartCall should succeed");
  transport.EmitConnectionLost("The call connection was lost.");
  Require(service.State() == call::CallState::kFailed, "connection loss should fail the call");
  service.StopCall(std::chrono::seconds(2));
  Require(service.State() == call::CallState::kIdle, "stop should clean up the failed call");
}

}  // namespace

int main() {
  TestAudioChunkerEmitsFixedFramesAndResets();
  TestTwoTracksProduceTimestampedPhrasesWithRoles();
  TestSecondStartIsRejectedUntilStop();
  TestStartFailuresRollBack();
  TestDeviceLossFailsTheCallAndStopsCleanly();
  TestStopHonorsDeadlineWithABlockingRecognizer();
  TestTransportLossFailsTheCall();
  std::cout << "call service tests passed\n";
  return 0;
}
