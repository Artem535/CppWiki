#ifndef CPPWIKI_SRC_CALL_QT_AUDIO_CAPTURE_H_
#define CPPWIKI_SRC_CALL_QT_AUDIO_CAPTURE_H_

#include <memory>

#include "call/audio_capture.h"

namespace cppwiki::call {

// Microphone capture through Qt Multimedia. A dedicated QThread owns the QAudioSource and its
// event loop, so device opening, readyRead handling and device-loss reporting run off the UI
// thread and off the plugin executor. Requires a QCoreApplication to exist.
class QtAudioCapture final : public IAudioCapture {
 public:
  QtAudioCapture();
  QtAudioCapture(const QtAudioCapture&) = delete;
  auto operator=(const QtAudioCapture&) -> QtAudioCapture& = delete;
  ~QtAudioCapture() override;

  [[nodiscard]] auto ListInputDevices() const -> std::vector<AudioDeviceInfo> override;
  void SetAudioHandler(AudioHandler handler) override;
  void SetErrorHandler(ErrorHandler handler) override;
  auto Start(std::string_view device_id, AudioFormat format, std::string* error) -> bool override;
  void Stop() override;

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace cppwiki::call

#endif  // CPPWIKI_SRC_CALL_QT_AUDIO_CAPTURE_H_
