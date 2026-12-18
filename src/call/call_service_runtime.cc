#include "call/call_service_runtime.h"

#include <memory>
#include <utility>

#include "call/livekit_call_transport.h"
#include "call/qt_audio_capture.h"
#include "call/sherpa_engine_factory.h"

namespace cppwiki::call {

auto MakeCallServicePluginDependencies(const CallServiceRuntimeOptions& options)
    -> plugins::CallServicePluginDependencies {
  plugins::CallServicePluginDependencies dependencies;
  dependencies.capture = [] { return std::make_unique<QtAudioCapture>(); };
  dependencies.transport = [] { return std::make_unique<LiveKitCallTransport>(); };
  dependencies.engine_factory = MakeSherpaEngineFactory(options.app_dir, options.tuning);
  dependencies.default_stop_deadline = options.default_stop_deadline;
  return dependencies;
}

}  // namespace cppwiki::call
