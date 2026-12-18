#ifndef CPPWIKI_SRC_CALL_CALL_SERVICE_RUNTIME_H_
#define CPPWIKI_SRC_CALL_CALL_SERVICE_RUNTIME_H_

#include <chrono>
#include <filesystem>

#include "plugins/call_service/call_service_plugin.h"
#include "transcription/transcription_tuning.h"

namespace cppwiki::call {

struct CallServiceRuntimeOptions {
  std::filesystem::path app_dir;
  transcription::TranscriptionTuning tuning;
  std::chrono::milliseconds default_stop_deadline{5000};
};

// Wires the production dependencies for the call service plugin: Qt Multimedia microphone
// capture, the LiveKit call transport and the sherpa-onnx transcription engine factory.
[[nodiscard]] auto MakeCallServicePluginDependencies(const CallServiceRuntimeOptions& options)
    -> plugins::CallServicePluginDependencies;

}  // namespace cppwiki::call

#endif  // CPPWIKI_SRC_CALL_CALL_SERVICE_RUNTIME_H_
