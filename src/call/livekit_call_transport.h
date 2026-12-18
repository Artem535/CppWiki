#ifndef CPPWIKI_SRC_CALL_LIVEKIT_CALL_TRANSPORT_H_
#define CPPWIKI_SRC_CALL_LIVEKIT_CALL_TRANSPORT_H_

#include <memory>

#include "call/call_transport.h"

namespace cppwiki::call {

// Audio-only LiveKit call transport: publishes the local microphone source and turns every
// subscribed remote audio track into mono PCM. Video, playback and screen share are out of scope
// for the meeting-transcription path. The LiveKit SDK is initialized lazily and its runtime is
// reference-counted across transport instances.
class LiveKitCallTransport final : public ICallTransport {
 public:
  LiveKitCallTransport();
  LiveKitCallTransport(const LiveKitCallTransport&) = delete;
  auto operator=(const LiveKitCallTransport&) -> LiveKitCallTransport& = delete;
  ~LiveKitCallTransport() override;

  auto Join(std::string_view url, std::string_view token, AudioFormat format,
            ICallTransportListener* listener, std::string* error) -> bool override;
  void Leave() override;
  auto SendLocalAudio(const int16_t* samples, std::size_t count, int sample_rate) -> bool override;

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace cppwiki::call

#endif  // CPPWIKI_SRC_CALL_LIVEKIT_CALL_TRANSPORT_H_
