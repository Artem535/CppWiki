#ifndef CPPWIKI_SRC_PLUGINS_CALL_SERVICE_CALL_SERVICE_PLUGIN_H_
#define CPPWIKI_SRC_PLUGINS_CALL_SERVICE_CALL_SERVICE_PLUGIN_H_

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

#include "call/call_service.h"
#include "plugins/api/plugin.h"

namespace cppwiki::plugins {

class PluginHost;

// What a platform host supplies to build call service instances. Tests inject fakes; the
// desktop runtime supplies the Qt capture, LiveKit transport and sherpa engine factory.
struct CallServicePluginDependencies {
  std::function<std::unique_ptr<call::IAudioCapture>()> capture;
  std::function<std::unique_ptr<call::ICallTransport>()> transport;
  call::CallService::EngineFactory engine_factory;
  std::chrono::milliseconds default_stop_deadline{5000};
};

// Tier A service plugin owning one call at a time. Its platform lifecycle is the service
// lifecycle; a call itself is started and stopped through the versioned event contract:
// `meeting.call.command.v1` in, `meeting.call.state.v1` and `meeting.transcript.phrase.v1` out.
// The call token is supplied with the start command and never stored or logged by the plugin.
class CallServicePlugin final : public IPlugin {
 public:
  explicit CallServicePlugin(CallServicePluginDependencies dependencies);
  CallServicePlugin(const CallServicePlugin&) = delete;
  auto operator=(const CallServicePlugin&) -> CallServicePlugin& = delete;
  ~CallServicePlugin() override;

  auto Start(IPluginContext& context) -> bool override;
  void Stop() override;

  // Direct control for a host view or the CLI harness; command-topic handling uses the same
  // methods. StartCall publishes a failure state event when it returns false.
  auto StartCall(const call::CallConfig& config, std::string* error) -> bool;
  void StopCall(std::chrono::milliseconds deadline);

  [[nodiscard]] auto State() const -> call::CallState;

 private:
  void HandleCommand(std::string_view payload);
  void SetCallMetadata(const std::string& workspace_id, const std::string& meeting_title);
  void ClearCallMetadata();
  [[nodiscard]] auto WorkspaceId() const -> std::string;
  [[nodiscard]] auto MeetingTitle() const -> std::string;
  void PublishPhrase(const std::string& call_id, const transcription::TranscribedPhrase& phrase);
  void PublishState(const std::string& call_id, call::CallState state, const std::string& reason);

  CallServicePluginDependencies dependencies_;
  IPluginContext* context_ = nullptr;
  std::unique_ptr<call::IAudioCapture> capture_;
  std::unique_ptr<call::ICallTransport> transport_;
  std::unique_ptr<call::CallService> call_service_;
  std::uint64_t command_subscription_ = 0;
  std::chrono::milliseconds stop_deadline_{5000};
  mutable std::mutex metadata_mutex_;
  std::string workspace_id_;
  std::string meeting_title_;
};

// Registers the call service plugin manifest and factory. Returns an empty string on success,
// otherwise the host's validation error. Omitting this call (or shipping a profile without the
// plugin) is how the service is disabled without touching the rest of the shell.
[[nodiscard]] auto RegisterCallServicePlugin(PluginHost& host,
                                             CallServicePluginDependencies dependencies)
    -> std::string;

}  // namespace cppwiki::plugins

#endif  // CPPWIKI_SRC_PLUGINS_CALL_SERVICE_CALL_SERVICE_PLUGIN_H_
