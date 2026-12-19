#include "plugins/meeting_summary/meeting_summary_plugin.h"

#include <QDate>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "call/call_events.h"
#include "meeting/meeting_recorder.h"
#include "plugins/api/services.h"
#include "plugins/host.h"
#include "prompter/prompter_engine.h"
#include "prompter/prompter_events.h"
#include "prompter/summary_pipeline.h"

namespace cppwiki::plugins {
namespace {

constexpr std::string_view kSummaryManifest = R"json({
  "id": "cppwiki.meeting.summary",
  "name": "Meeting summary",
  "version": "0.1.0",
  "api_version": 1,
  "min_platform_version": "0.1.0",
  "kind": "service",
  "permissions": {
    "events": {
      "publish": ["meeting.summary.state.v1"],
      "subscribe": ["meeting.call.state.v1", "meeting.transcript.phrase.v1",
                     "meeting.summary.command.v1"]
    }
  }
})json";

auto SummaryHasContent(const QJsonObject& summary) -> bool {
  if (!summary.value(QStringLiteral("overview"))
           .toObject()
           .value(QStringLiteral("text"))
           .toString()
           .trimmed()
           .isEmpty()) {
    return true;
  }
  for (const auto& key :
       {QStringLiteral("key_points"), QStringLiteral("tasks"), QStringLiteral("open_questions")}) {
    if (!summary.value(key).toArray().isEmpty()) {
      return true;
    }
  }
  return false;
}

}  // namespace

struct MeetingSummaryPlugin::Run {
  std::string call_id;
  std::uint64_t generation = 0;
  bool cancelled = false;
};

MeetingSummaryPlugin::MeetingSummaryPlugin(MeetingSummaryPluginDependencies dependencies)
    : dependencies_(std::move(dependencies)) {}

MeetingSummaryPlugin::~MeetingSummaryPlugin() {
  Stop();
}

auto MeetingSummaryPlugin::Start(IPluginContext& context) -> bool {
  if (context_ != nullptr) {
    return true;
  }
  if (!dependencies_.recorder) {
    return false;
  }
  context_ = &context;
  runner_ = std::make_unique<prompter::GenerationRunner>(dependencies_.engine_factory);
  state_subscription_ = context.Events().Subscribe(
      call::kCallStateTopic, [this](std::string_view payload) { HandleState(payload); });
  phrase_subscription_ = context.Events().Subscribe(
      call::kTranscriptPhraseTopic, [this](std::string_view payload) { HandlePhrase(payload); });
  command_subscription_ = context.Events().Subscribe(
      prompter::kSummaryCommandTopic, [this](std::string_view payload) { HandleCommand(payload); });
  if (state_subscription_ == 0 || phrase_subscription_ == 0 || command_subscription_ == 0) {
    Stop();
    return false;
  }
  return true;
}

void MeetingSummaryPlugin::Stop() {
  if (context_ != nullptr) {
    if (state_subscription_ != 0) {
      context_->Events().Unsubscribe(state_subscription_);
      state_subscription_ = 0;
    }
    if (phrase_subscription_ != 0) {
      context_->Events().Unsubscribe(phrase_subscription_);
      phrase_subscription_ = 0;
    }
    if (command_subscription_ != 0) {
      context_->Events().Unsubscribe(command_subscription_);
      command_subscription_ = 0;
    }
  }
  {
    std::lock_guard lock(mutex_);
    if (current_run_) {
      current_run_->cancelled = true;
      current_run_.reset();
    }
  }
  if (runner_) {
    runner_->Cancel();
    runner_.reset();
  }
  {
    std::lock_guard lock(mutex_);
    transcripts_.clear();
    ended_calls_.clear();
  }
  context_ = nullptr;
}

void MeetingSummaryPlugin::HandleState(std::string_view payload) {
  const auto document =
      QJsonDocument::fromJson(QByteArray(payload.data(), static_cast<qsizetype>(payload.size())));
  if (!document.isObject()) {
    return;
  }
  const auto object = document.object();
  const auto call_id = object.value(QStringLiteral("call_id")).toString().toStdString();
  const auto state = object.value(QStringLiteral("state")).toString().toStdString();
  if (call_id.empty()) {
    return;
  }

  if (state == "running") {
    std::shared_ptr<Run> previous;
    {
      std::lock_guard lock(mutex_);
      transcripts_[call_id] = {};
      ended_calls_.erase(call_id);
      if (current_run_ && current_run_->call_id == call_id) {
        previous = current_run_;
        previous->cancelled = true;
        current_run_.reset();
      }
    }
    if (previous) {
      if (runner_) {
        runner_->Cancel();
      }
      PublishState(previous->call_id, previous->generation, "cancelled", "");
    }
    return;
  }

  if (state == "idle") {
    std::vector<QJsonObject> utterances;
    bool have_transcript = false;
    {
      std::lock_guard lock(mutex_);
      ended_calls_.insert(call_id);
      const auto found = transcripts_.find(call_id);
      if (found != transcripts_.end()) {
        utterances = found->second;
        have_transcript = true;
      }
    }
    if (have_transcript) {
      StartSummaryRun(call_id, std::move(utterances));
    }
    return;
  }

  if (state == "failed") {
    std::shared_ptr<Run> previous;
    {
      std::lock_guard lock(mutex_);
      ended_calls_.insert(call_id);
      transcripts_.erase(call_id);
      if (current_run_ && current_run_->call_id == call_id) {
        previous = current_run_;
        previous->cancelled = true;
        current_run_.reset();
      }
    }
    if (previous) {
      if (runner_) {
        runner_->Cancel();
      }
      PublishState(previous->call_id, previous->generation, "cancelled", "");
    }
  }
}

void MeetingSummaryPlugin::HandlePhrase(std::string_view payload) {
  const auto document =
      QJsonDocument::fromJson(QByteArray(payload.data(), static_cast<qsizetype>(payload.size())));
  if (!document.isObject()) {
    return;
  }
  const auto object = document.object();
  const auto call_id = object.value(QStringLiteral("call_id")).toString().toStdString();
  const auto evidence_id = object.value(QStringLiteral("evidence_id")).toString().toStdString();
  const auto speaker = object.value(QStringLiteral("speaker_name")).toString().toStdString();
  const auto text = object.value(QStringLiteral("text")).toString().toStdString();
  const auto start = object.value(QStringLiteral("start_ms"));
  const auto end = object.value(QStringLiteral("end_ms"));
  if (call_id.empty() || evidence_id.empty() || speaker.empty() || text.empty() ||
      !start.isDouble() || !end.isDouble() || start.toInteger() < 0 || end.toInteger() < 0) {
    return;
  }
  QJsonObject utterance{
      {QStringLiteral("id"), QString::fromStdString(evidence_id)},
      {QStringLiteral("speaker"), QString::fromStdString(speaker)},
      {QStringLiteral("text"), QString::fromStdString(text)},
      {QStringLiteral("start_ms"), start.toInteger()},
      {QStringLiteral("end_ms"), end.toInteger()},
  };
  std::lock_guard lock(mutex_);
  if (ended_calls_.contains(call_id)) {
    return;
  }
  transcripts_[call_id].push_back(std::move(utterance));
}

void MeetingSummaryPlugin::HandleCommand(std::string_view payload) {
  const auto document =
      QJsonDocument::fromJson(QByteArray(payload.data(), static_cast<qsizetype>(payload.size())));
  if (!document.isObject()) {
    return;
  }
  const auto object = document.object();
  const auto action = object.value(QStringLiteral("action")).toString().toStdString();
  const auto call_id = object.value(QStringLiteral("call_id")).toString().toStdString();

  if (action == "cancel") {
    std::shared_ptr<Run> run;
    {
      std::lock_guard lock(mutex_);
      if (current_run_ && (call_id.empty() || current_run_->call_id == call_id)) {
        run = current_run_;
        run->cancelled = true;
        current_run_.reset();
      }
    }
    if (run) {
      if (runner_) {
        runner_->Cancel();
      }
      PublishState(run->call_id, run->generation, "cancelled", "");
    }
    return;
  }

  if (action == "summarize" && !call_id.empty()) {
    std::vector<QJsonObject> utterances;
    {
      std::lock_guard lock(mutex_);
      const auto found = transcripts_.find(call_id);
      if (found != transcripts_.end()) {
        utterances = found->second;
      }
    }
    StartSummaryRun(call_id, std::move(utterances));
  }
}

void MeetingSummaryPlugin::StartSummaryRun(const std::string& call_id,
                                           std::vector<QJsonObject> utterances) {
  if (!context_ || !runner_) {
    return;
  }
  auto run = std::make_shared<Run>();
  run->call_id = call_id;
  std::shared_ptr<Run> previous;
  {
    std::lock_guard lock(mutex_);
    previous = current_run_;
    if (previous) {
      previous->cancelled = true;
    }
    run->generation = ++generation_sequence_;
    current_run_ = run;
  }
  if (previous) {
    PublishState(previous->call_id, previous->generation, "cancelled", "");
  }
  PublishState(run->call_id, run->generation, "running", "");

  auto job = [utterances = std::move(utterances)](prompter::PrompterEngine& engine) -> QJsonValue {
    QJsonArray sources;
    for (const auto& utterance : utterances) {
      sources.append(utterance);
    }
    prompter::Generate generate = [&engine](const QString& system, const QByteArray& payload,
                                            const QByteArray& schema) -> QJsonValue {
      return engine.generate(system, payload, schema);
    };
    return QJsonValue(prompter::processSummary(
        sources,
        prompter::SummaryContext{.callDate = QDate::currentDate(), .agreements = {}}, generate));
  };
  runner_->Start(std::move(job),
                 [this, run](std::uint64_t, const QJsonValue& value, const std::string& error) {
                   HandleSummaryResult(run, value, error);
                 });
}

void MeetingSummaryPlugin::HandleSummaryResult(const std::shared_ptr<Run>& run,
                                               const QJsonValue& value, const std::string& error) {
  std::lock_guard lock(mutex_);
  if (current_run_ != run) {
    return;
  }
  if (!error.empty()) {
    current_run_.reset();
    PublishState(run->call_id, run->generation, "failed", error);
    return;
  }
  if (!value.isObject()) {
    current_run_.reset();
    PublishState(run->call_id, run->generation, "failed",
                 "The summary model returned invalid output.");
    return;
  }
  const auto summary = value.toObject();
  std::string save_error;
  if (!dependencies_.recorder ||
      !dependencies_.recorder->SetSummary(run->call_id, summary, &save_error)) {
    current_run_.reset();
    PublishState(run->call_id, run->generation, "failed",
                 save_error.empty() ? "The summary could not be attached to the meeting record."
                                    : save_error);
    return;
  }
  current_run_.reset();
  PublishState(run->call_id, run->generation,
               SummaryHasContent(summary) ? "completed" : "insufficient_data", "");
}

void MeetingSummaryPlugin::PublishState(const std::string& call_id, std::uint64_t generation,
                                        std::string_view state, const std::string& error) {
  if (context_ == nullptr) {
    return;
  }
  QJsonObject payload{
      {QStringLiteral("call_id"), QString::fromStdString(call_id)},
      {QStringLiteral("generation"), static_cast<qint64>(generation)},
      {QStringLiteral("state"),
       QString::fromUtf8(state.data(), static_cast<qsizetype>(state.size()))},
      {QStringLiteral("error"), QString::fromStdString(error)},
  };
  context_->Events().Publish(prompter::kSummaryStateTopic,
                             QJsonDocument(payload).toJson(QJsonDocument::Compact).toStdString());
}

auto RegisterMeetingSummaryPlugin(PluginHost& host, MeetingSummaryPluginDependencies dependencies)
    -> std::string {
  return host.Register(kSummaryManifest, PluginTier::kNative,
                       [dependencies = std::move(dependencies)]() mutable {
                         return std::make_unique<MeetingSummaryPlugin>(std::move(dependencies));
                       });
}

}  // namespace cppwiki::plugins
