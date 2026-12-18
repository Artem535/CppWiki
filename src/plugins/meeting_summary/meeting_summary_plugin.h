#ifndef CPPWIKI_SRC_PLUGINS_MEETING_SUMMARY_MEETING_SUMMARY_PLUGIN_H_
#define CPPWIKI_SRC_PLUGINS_MEETING_SUMMARY_MEETING_SUMMARY_PLUGIN_H_

#include <QJsonObject>
#include <QJsonValue>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "plugins/api/plugin.h"
#include "prompter/generation_runner.h"

namespace cppwiki::meeting {
class MeetingRecorder;
}

namespace cppwiki::plugins {

class PluginHost;

// What the platform supplies to the summary plugin. The engine factory owns model/provider
// configuration and credentials; the plugin never sees an API key.
struct MeetingSummaryPluginDependencies {
  std::shared_ptr<meeting::MeetingRecorder> recorder;
  prompter::EngineFactory engine_factory;
};

// Tier A service plugin. It consumes call transcript events, runs the Sessio summary pipeline over
// the finished transcript off the event executor, and attaches only a complete format-2 summary to
// the meeting record. Starting a new summary run cancels the previous generation.
class MeetingSummaryPlugin final : public IPlugin {
 public:
  explicit MeetingSummaryPlugin(MeetingSummaryPluginDependencies dependencies);
  MeetingSummaryPlugin(const MeetingSummaryPlugin&) = delete;
  auto operator=(const MeetingSummaryPlugin&) -> MeetingSummaryPlugin& = delete;
  ~MeetingSummaryPlugin() override;

  auto Start(IPluginContext& context) -> bool override;
  void Stop() override;

 private:
  struct Run;

  void HandleState(std::string_view payload);
  void HandlePhrase(std::string_view payload);
  void HandleCommand(std::string_view payload);
  void StartSummaryRun(const std::string& call_id, std::vector<QJsonObject> utterances);
  void HandleSummaryResult(const std::shared_ptr<Run>& run, const QJsonValue& value,
                           const std::string& error);
  void PublishState(const std::string& call_id, std::uint64_t generation, std::string_view state,
                    const std::string& error);

  MeetingSummaryPluginDependencies dependencies_;
  IPluginContext* context_ = nullptr;
  std::unique_ptr<prompter::GenerationRunner> runner_;
  std::uint64_t state_subscription_ = 0;
  std::uint64_t phrase_subscription_ = 0;
  std::uint64_t command_subscription_ = 0;

  mutable std::mutex mutex_;
  std::map<std::string, std::vector<QJsonObject>> transcripts_;
  std::set<std::string> ended_calls_;
  std::shared_ptr<Run> current_run_;
  std::uint64_t generation_sequence_ = 0;
};

// Registers the summary plugin manifest and factory. Returns an empty string on success.
[[nodiscard]] auto RegisterMeetingSummaryPlugin(PluginHost& host,
                                                MeetingSummaryPluginDependencies dependencies)
    -> std::string;

}  // namespace cppwiki::plugins

#endif  // CPPWIKI_SRC_PLUGINS_MEETING_SUMMARY_MEETING_SUMMARY_PLUGIN_H_
