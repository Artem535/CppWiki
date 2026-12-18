#ifndef CPPWIKI_SRC_CALL_CALL_TYPES_H_
#define CPPWIKI_SRC_CALL_CALL_TYPES_H_

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cppwiki::call {

// Audio exchanged with capture and transport is mono int16. The transcription engine resamples
// from sample_rate to its recogniser rate per track.
struct AudioFormat {
  int sample_rate = 48000;
  int channels = 1;
};

struct AudioDeviceInfo {
  std::string id;
  std::string name;
  bool is_default = false;
};

struct CallConfig {
  std::string url;
  std::string token;
  // Empty selects the platform's default input device.
  std::string input_device;
  AudioFormat format;
  // Display name of the local (host) track. Empty becomes "Host".
  std::string host_name;
  // Meeting-record context carried on state/phrase events. The call service itself does not use
  // these; the meeting recorder creates the document in `workspace_id` with `meeting_title`.
  std::string workspace_id;
  std::string meeting_title;
  // Upper bound for releasing audio devices and draining the transcription engine on stop.
  std::chrono::milliseconds stop_deadline{5000};
  // Empty lets the call service assign one. The id is carried on every phrase event.
  std::string call_id;
};

enum class CallState : std::uint8_t {
  kIdle,
  kStarting,
  kRunning,
  kStopping,
  kFailed,
};

[[nodiscard]] auto ToString(CallState state) -> std::string_view;

struct ParticipantInfo {
  std::string id;
  std::string display_name;
};

}  // namespace cppwiki::call

#endif  // CPPWIKI_SRC_CALL_CALL_TYPES_H_
