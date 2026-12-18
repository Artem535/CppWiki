#ifndef CPPWIKI_SRC_CALL_CALL_TRANSPORT_H_
#define CPPWIKI_SRC_CALL_CALL_TRANSPORT_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

#include "call/call_types.h"

namespace cppwiki::call {

// Callbacks a transport delivers from its own threads. OnParticipantJoined is delivered before
// the first OnParticipantAudio for that participant; OnParticipantTrackChanged means the same
// participant's audio source was replaced and its current engine track should be reset.
class ICallTransportListener {
 public:
  virtual ~ICallTransportListener() = default;

  virtual void OnParticipantJoined(const ParticipantInfo& participant) = 0;
  virtual void OnParticipantLeft(std::string_view participant_id) = 0;
  virtual void OnParticipantAudio(std::string_view participant_id, const int16_t* samples,
                                  std::size_t count, int sample_rate) = 0;
  virtual void OnParticipantTrackChanged(std::string_view participant_id) {
    (void)participant_id;
  }
  virtual void OnConnectionLost(const std::string& reason) {
    (void)reason;
  }
  virtual void OnTransportError(const std::string& reason) {
    (void)reason;
  }
};

// A call transport publishes the local host audio and delivers remote participant audio. The
// credentials stay in the transport for the lifetime of the call and are passed back out
// nowhere; Start/Leave are serialized by the call service.
class ICallTransport {
 public:
  virtual ~ICallTransport() = default;

  // Joins `url` with `token` and starts delivering remote participants to `listener`. The
  // listener must outlive the joined period. On failure returns false and fills `error`.
  virtual auto Join(std::string_view url, std::string_view token, AudioFormat format,
                    ICallTransportListener* listener, std::string* error) -> bool = 0;

  // Idempotent. Leaves the room and stops all participant audio callbacks before returning.
  virtual void Leave() = 0;

  // Publishes local host PCM. Called from the capture callback thread; returns false when the
  // transport is not joined or cannot accept the format.
  virtual auto SendLocalAudio(const int16_t* samples, std::size_t count, int sample_rate)
      -> bool = 0;
};

}  // namespace cppwiki::call

#endif  // CPPWIKI_SRC_CALL_CALL_TRANSPORT_H_
