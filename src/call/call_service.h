#ifndef CPPWIKI_SRC_CALL_CALL_SERVICE_H_
#define CPPWIKI_SRC_CALL_CALL_SERVICE_H_

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

#include "call/audio_capture.h"
#include "call/call_transport.h"
#include "call/call_types.h"
#include "transcription/transcription_engine.h"

namespace cppwiki::call {

// One call: microphone capture and remote participant audio go into one transcription engine,
// and local audio is handed to the call transport for publication. The service owns the engine's
// thread lifecycle and maps capture/transport track events onto engine tracks.
//
// Handlers are invoked from the engine's decode thread, the capture thread, the transport's
// callback thread, or the thread calling StartCall/StopCall; they must not re-enter StartCall or
// StopCall. StopCall with a deadline releases capture and transport synchronously, waits for the
// engine drain only up to the remaining budget, and detaches an overrunning engine drain so the
// caller stays responsive. Phrases still delivered while draining are emitted before StopCall
// returns; once the budget is spent, later phrases from the stopped call are dropped.
class CallService final : private ICallTransportListener {
 public:
  using EngineFactory = std::function<std::shared_ptr<transcription::TranscriptionEngine>(
      transcription::EngineCallbacks callbacks, std::string* error)>;
  using PhraseHandler = std::function<void(const std::string& call_id,
                                           const transcription::TranscribedPhrase& phrase)>;
  using StateHandler =
      std::function<void(const std::string& call_id, CallState state, const std::string& reason)>;

  CallService(IAudioCapture& capture, ICallTransport& transport, EngineFactory engine_factory);
  CallService(const CallService&) = delete;
  auto operator=(const CallService&) -> CallService& = delete;
  ~CallService();

  // Starts a call. A second StartCall while a call is starting or running is rejected. On a
  // synchronous failure (bad configuration, model load, device open, join) returns false and
  // leaves the service idle with `error` set; the call id of the failed attempt is dropped.
  auto StartCall(CallConfig config, std::string* error) -> bool;

  // Stops the active call and returns the service to idle. Stops capture first, then leaves the
  // transport, then drains the engine within the remaining part of `deadline`. Idempotent.
  void StopCall(std::chrono::milliseconds deadline);

  [[nodiscard]] auto State() const -> CallState;
  [[nodiscard]] auto CallId() const -> std::string;

  void SetPhraseHandler(PhraseHandler handler);
  void SetStateHandler(StateHandler handler);

 private:
  struct CallContext;

  // ICallTransportListener
  void OnParticipantJoined(const ParticipantInfo& participant) override;
  void OnParticipantLeft(std::string_view participant_id) override;
  void OnParticipantAudio(std::string_view participant_id, const int16_t* samples,
                          std::size_t count, int sample_rate) override;
  void OnParticipantTrackChanged(std::string_view participant_id) override;
  void OnConnectionLost(const std::string& reason) override;
  void OnTransportError(const std::string& reason) override;

  void HandleCaptureAudio(const int16_t* samples, std::size_t count, int rate);
  void HandleCaptureError(const std::string& message);
  void FailCall(const std::string& reason);
  void ChangeState(CallState state, std::string reason);

  IAudioCapture& capture_;
  ICallTransport& transport_;
  EngineFactory engine_factory_;

  mutable std::mutex mutex_;
  std::mutex transition_mutex_;
  CallState state_ = CallState::kIdle;
  std::string call_id_;
  std::string host_track_id_;
  std::string host_display_name_;
  std::shared_ptr<transcription::TranscriptionEngine> engine_;
  std::shared_ptr<CallContext> context_;
  std::map<std::string, std::string> participant_tracks_;
  std::chrono::steady_clock::time_point start_time_{};
  std::uint64_t track_generation_ = 0;
  PhraseHandler phrase_handler_;
  StateHandler state_handler_;
};

}  // namespace cppwiki::call

#endif  // CPPWIKI_SRC_CALL_CALL_SERVICE_H_
