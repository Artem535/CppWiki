#ifndef CPPWIKI_SRC_CALL_AUDIO_CAPTURE_H_
#define CPPWIKI_SRC_CALL_AUDIO_CAPTURE_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "call/call_types.h"

namespace cppwiki::call {

// A microphone capture backend. Start/Stop are called from the call service's owner thread;
// audio and error handlers run on the backend's own callback thread, never on a caller's thread
// by contract. Stop must return only after no handler can run again.
class IAudioCapture {
 public:
  using AudioHandler = std::function<void(const int16_t* samples, std::size_t count, int rate)>;
  using ErrorHandler = std::function<void(const std::string& message)>;

  virtual ~IAudioCapture() = default;

  [[nodiscard]] virtual auto ListInputDevices() const -> std::vector<AudioDeviceInfo> = 0;

  virtual void SetAudioHandler(AudioHandler handler) = 0;
  virtual void SetErrorHandler(ErrorHandler handler) = 0;

  // Opens `device_id` (empty means the platform default) with `format`. On failure returns false
  // and fills `error` with a message suitable for a user.
  virtual auto Start(std::string_view device_id, AudioFormat format, std::string* error)
      -> bool = 0;

  // Idempotent. Stops capture, releases the device and any callback resources.
  virtual void Stop() = 0;
};

}  // namespace cppwiki::call

#endif  // CPPWIKI_SRC_CALL_AUDIO_CAPTURE_H_
