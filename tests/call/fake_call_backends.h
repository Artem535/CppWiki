#ifndef CPPWIKI_TESTS_CALL_FAKE_CALL_BACKENDS_H_
#define CPPWIKI_TESTS_CALL_FAKE_CALL_BACKENDS_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "call/audio_capture.h"
#include "call/call_transport.h"
#include "call/call_types.h"

namespace cppwiki::call::testing {

class FakeCapture final : public IAudioCapture {
 public:
  [[nodiscard]] auto ListInputDevices() const -> std::vector<AudioDeviceInfo> override {
    return {AudioDeviceInfo{"mic-1", "Fake microphone", true}};
  }

  void SetAudioHandler(AudioHandler handler) override {
    audio_handler_ = std::move(handler);
  }

  void SetErrorHandler(ErrorHandler handler) override {
    error_handler_ = std::move(handler);
  }

  auto Start(std::string_view device_id, AudioFormat format, std::string* error) -> bool override {
    ++starts;
    if (fail_start) {
      if (error != nullptr) {
        *error = "Fake microphone is unavailable.";
      }
      return false;
    }
    started = true;
    device = std::string(device_id);
    format_used = format;
    return true;
  }

  void Stop() override {
    if (started) {
      started = false;
      ++stops;
    }
  }

  void EmitAudio(const std::vector<int16_t>& samples) {
    if (audio_handler_) {
      audio_handler_(samples.data(), samples.size(), format_used.sample_rate);
    }
  }

  void EmitError(const std::string& message) {
    if (error_handler_) {
      error_handler_(message);
    }
  }

  bool fail_start = false;
  bool started = false;
  int starts = 0;
  int stops = 0;
  std::string device;
  AudioFormat format_used;
  AudioHandler audio_handler_;
  ErrorHandler error_handler_;
};

class FakeTransport final : public ICallTransport {
 public:
  auto Join(std::string_view url, std::string_view token, AudioFormat format,
            ICallTransportListener* listener, std::string* error) -> bool override {
    if (fail_join) {
      if (error != nullptr) {
        *error = "Fake join failure.";
      }
      return false;
    }
    if (joined) {
      if (error != nullptr) {
        *error = "Already joined.";
      }
      return false;
    }
    joined = true;
    listener_ = listener;
    format_ = format;
    join_url = std::string(url);
    join_token = std::string(token);
    ++joins;
    return true;
  }

  void Leave() override {
    ++leaves;
    joined = false;
    listener_ = nullptr;
  }

  auto SendLocalAudio(const int16_t* samples, std::size_t count, int sample_rate) -> bool override {
    (void)sample_rate;
    if (!joined) {
      return false;
    }
    sent_samples += count;
    (void)samples;
    return true;
  }

  void EmitParticipantJoined(const ParticipantInfo& participant) {
    if (listener_ != nullptr) {
      listener_->OnParticipantJoined(participant);
    }
  }

  void EmitParticipantAudio(const std::string& participant_id,
                            const std::vector<int16_t>& samples) {
    if (listener_ != nullptr) {
      listener_->OnParticipantAudio(participant_id, samples.data(), samples.size(),
                                    format_.sample_rate);
    }
  }

  void EmitParticipantLeft(const std::string& participant_id) {
    if (listener_ != nullptr) {
      listener_->OnParticipantLeft(participant_id);
    }
  }

  void EmitParticipantTrackChanged(const std::string& participant_id) {
    if (listener_ != nullptr) {
      listener_->OnParticipantTrackChanged(participant_id);
    }
  }

  void EmitConnectionLost(const std::string& reason) {
    if (listener_ != nullptr) {
      listener_->OnConnectionLost(reason);
    }
  }

  bool fail_join = false;
  bool joined = false;
  int joins = 0;
  int leaves = 0;
  std::size_t sent_samples = 0;
  std::string join_url;
  std::string join_token;
  AudioFormat format_;
  ICallTransportListener* listener_ = nullptr;
};

}  // namespace cppwiki::call::testing

#endif  // CPPWIKI_TESTS_CALL_FAKE_CALL_BACKENDS_H_
