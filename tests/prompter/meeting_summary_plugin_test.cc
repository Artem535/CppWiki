#include "plugins/meeting_summary/meeting_summary_plugin.h"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QStringList>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "call/call_events.h"
#include "document/meeting_document_schema.h"
#include "meeting/meeting_recorder.h"
#include "plugins/executor.h"
#include "plugins/host.h"
#include "prompter/prompter_engine.h"
#include "prompter/prompter_events.h"
#include "prompter/prompter_pipeline.h"
#include "storage/file_document_repository.h"

namespace {

namespace call = cppwiki::call;
namespace document = cppwiki::document;
namespace meeting = cppwiki::meeting;
namespace plugins = cppwiki::plugins;
namespace prompter = cppwiki::prompter;
namespace storage = cppwiki::storage;

void Require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

struct EngineScript {
  enum class Mode { kSummary, kBlock };
  std::mutex mutex;
  std::condition_variable condition;
  Mode mode = Mode::kSummary;
  bool started = false;
  bool cancelled = false;
  std::atomic<int> generate_calls{0};
};

class ScriptedSummaryEngine final : public prompter::PrompterEngine {
 public:
  explicit ScriptedSummaryEngine(std::shared_ptr<EngineScript> script)
      : script_(std::move(script)) {}

  auto generate(const QString&, const QByteArray& payload, const QByteArray&) -> QJsonValue override {
    {
      std::lock_guard lock(script_->mutex);
      ++script_->generate_calls;
      script_->started = true;
    }
    script_->condition.notify_all();
    {
      std::unique_lock lock(script_->mutex);
      if (script_->mode == EngineScript::Mode::kBlock) {
        script_->condition.wait(lock, [this] { return script_->cancelled; });
        throw prompter::PipelineError("cancelled");
      }
    }
    const auto input = QJsonDocument::fromJson(payload).object();
    if (input.contains(QStringLiteral("utterances"))) {
      const auto utterances = input.value(QStringLiteral("utterances")).toArray();
      const auto id = utterances.isEmpty() ? QStringLiteral("u1")
                                           : utterances.first().toObject().value(QStringLiteral("id")).toString();
      QJsonObject item{
          {QStringLiteral("text"), QStringLiteral("Point ") + id},
          {QStringLiteral("evidence_ids"), QJsonArray{id}},
      };
      return QJsonObject{
          {QStringLiteral("note"), item},
          {QStringLiteral("key_points"), QJsonArray{item}},
          {QStringLiteral("tasks"), QJsonArray{}},
          {QStringLiteral("open_questions"), QJsonArray{}},
      };
    }
    QStringList parts;
    QString id;
    for (const auto& note : input.value(QStringLiteral("notes")).toArray()) {
      parts.append(note.toObject().value(QStringLiteral("text")).toString());
      if (id.isEmpty()) {
        id = note.toObject().value(QStringLiteral("evidence_ids")).toArray().first().toString();
      }
    }
    return QJsonObject{
        {QStringLiteral("overview"),
         QJsonObject{
             {QStringLiteral("text"), QStringLiteral("Overview: ") + parts.join(QStringLiteral("; "))},
             {QStringLiteral("evidence_ids"), QJsonArray{id}},
         }},
    };
  }

  void cancel() override {
    {
      std::lock_guard lock(script_->mutex);
      script_->cancelled = true;
    }
    script_->condition.notify_all();
  }

 private:
  std::shared_ptr<EngineScript> script_;
};

struct StateCapture {
  std::mutex mutex;
  std::condition_variable condition;
  std::vector<QJsonObject> states;

  void OnState(std::string_view payload) {
    const auto parsed = QJsonDocument::fromJson(
        QByteArray(payload.data(), static_cast<qsizetype>(payload.size())));
    if (!parsed.isObject()) {
      return;
    }
    {
      std::lock_guard lock(mutex);
      states.push_back(parsed.object());
    }
    condition.notify_all();
  }

  auto WaitForState(const QString& call_id, const QString& state) -> bool {
    std::unique_lock lock(mutex);
    return condition.wait_for(lock, std::chrono::seconds(5), [&] {
      for (const auto& item : states) {
        if (item.value(QStringLiteral("call_id")).toString() == call_id &&
            item.value(QStringLiteral("state")).toString() == state) {
          return true;
        }
      }
      return false;
    });
  }

  auto FindState(const QString& call_id, const QString& state) -> QJsonObject {
    std::lock_guard lock(mutex);
    for (const auto& item : states) {
      if (item.value(QStringLiteral("call_id")).toString() == call_id &&
          item.value(QStringLiteral("state")).toString() == state) {
        return item;
      }
    }
    return {};
  }
};

auto Publish(plugins::PluginHost& host, std::string_view topic, const QJsonObject& object) -> bool {
  const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
  return host.Bus().Publish(topic, std::string_view(bytes.constData(),
                                                    static_cast<std::size_t>(bytes.size()))) > 0;
}

auto PhraseEvent(const std::string& call_id, const std::string& id, const std::string& text)
    -> QJsonObject {
  return QJsonObject{
      {QStringLiteral("call_id"), QString::fromStdString(call_id)},
      {QStringLiteral("evidence_id"), QString::fromStdString(id)},
      {QStringLiteral("track_id"), QStringLiteral("host#1")},
      {QStringLiteral("role"), QStringLiteral("host")},
      {QStringLiteral("speaker_name"), QStringLiteral("Dana")},
      {QStringLiteral("start_ms"), 0},
      {QStringLiteral("end_ms"), 1000},
      {QStringLiteral("text"), QString::fromStdString(text)},
      {QStringLiteral("workspace_id"), QStringLiteral("engineering")},
      {QStringLiteral("meeting_title"), QStringLiteral("Weekly sync")},
  };
}

auto RunningEvent(const std::string& call_id) -> QJsonObject {
  return QJsonObject{
      {QStringLiteral("call_id"), QString::fromStdString(call_id)},
      {QStringLiteral("state"), QStringLiteral("running")},
      {QStringLiteral("workspace_id"), QStringLiteral("engineering")},
      {QStringLiteral("meeting_title"), QStringLiteral("Weekly sync")},
  };
}

auto IdleEvent(const std::string& call_id) -> QJsonObject {
  return QJsonObject{
      {QStringLiteral("call_id"), QString::fromStdString(call_id)},
      {QStringLiteral("state"), QStringLiteral("idle")},
  };
}

struct TestContext {
  plugins::InlineExecutor executor_;
  std::shared_ptr<storage::FileDocumentRepository> repository;
  std::shared_ptr<meeting::MeetingRecorder> recorder;
  std::shared_ptr<EngineScript> script;
  StateCapture capture;
  std::unique_ptr<plugins::PluginHost> host;

  ~TestContext() {
    if (host) {
      host->StopAll();
    }
  }

  TestContext() {
    const auto directory =
        std::filesystem::temp_directory_path() / "cppwiki-summary-plugin-test";
    std::filesystem::remove_all(directory);
    repository = std::make_shared<storage::FileDocumentRepository>(
        storage::FileDocumentRepositoryOptions{.storage_directory = directory});
    recorder = std::make_shared<meeting::MeetingRecorder>(repository, "tester");
    script = std::make_shared<EngineScript>();
    host = std::make_unique<plugins::PluginHost>(executor_, plugins::PlatformServices{});
    Require(recorder->Attach(host->Bus()), "the recorder should attach to the event bus");
    plugins::MeetingSummaryPluginDependencies dependencies;
    dependencies.recorder = recorder;
    dependencies.engine_factory = [script = script]() {
      return std::make_unique<ScriptedSummaryEngine>(script);
    };
    Require(plugins::RegisterMeetingSummaryPlugin(*host, std::move(dependencies)).empty(),
            "the summary plugin should register");
    host->Bus().Subscribe(prompter::kSummaryStateTopic,
                          [this](std::string_view payload) { capture.OnState(payload); });
    host->StartAll();
    Require(host->State("cppwiki.meeting.summary") == plugins::PluginState::kStarted,
            "the summary plugin should start");
  }

};

void TestSummaryGenerationAttachesLeafAndOverview() {
  TestContext context;
  Require(Publish(*context.host, call::kCallStateTopic, RunningEvent("call-summary-1")),
          "the running event should publish");
  Require(Publish(*context.host, call::kTranscriptPhraseTopic,
                  PhraseEvent("call-summary-1", "call-summary-1:host#1:0:1000", "first")),
          "the first phrase should publish");
  Require(Publish(*context.host, call::kTranscriptPhraseTopic,
                  PhraseEvent("call-summary-1", "call-summary-1:host#1:1000:2000", "second")),
          "the second phrase should publish");
  Require(Publish(*context.host, call::kCallStateTopic, IdleEvent("call-summary-1")),
          "the idle event should publish");
  Require(context.capture.WaitForState("call-summary-1", "completed"),
          "the summary run should complete");

  const auto state = context.capture.FindState("call-summary-1", "completed");
  Require(state.value(QStringLiteral("generation")).toInteger() > 0,
          "a completed summary should carry a generation id");
  const auto document_id = context.recorder->DocumentIdForCall("call-summary-1");
  Require(document_id.has_value(), "the call should have a meeting document");
  const auto loaded = context.repository->LoadDocument(*document_id);
  Require(loaded.document.has_value(), "the summarized meeting should load");
  document::MeetingDocument parsed;
  Require(document::ParseMeetingDocument(loaded.document->raw_snapshot_json, &parsed, nullptr),
          "the summarized meeting should parse");
  Require(parsed.summary.has_value(), "the summary should be attached to the meeting");
  Require(parsed.summary->value(QStringLiteral("overview"))
                  .toObject()
                  .value(QStringLiteral("text"))
                  .toString()
                  .startsWith(QStringLiteral("Overview: ")),
          "the overview should be stored");
  for (const auto& point : parsed.summary->value(QStringLiteral("key_points")).toArray()) {
    for (const auto& id : point.toObject().value(QStringLiteral("evidence_ids")).toArray()) {
      Require(document::FindMeetingPhraseByEvidenceId(parsed, id.toString().toStdString()) !=
                  nullptr,
              "every summary citation should resolve to a stored phrase");
    }
  }
}

void TestEmptyTranscriptIsHonestNoDataWithoutModel() {
  TestContext context;
  Require(Publish(*context.host, call::kCallStateTopic, RunningEvent("call-empty")),
          "the running event should publish");
  Require(Publish(*context.host, call::kCallStateTopic, IdleEvent("call-empty")),
          "the idle event should publish");
  Require(context.capture.WaitForState("call-empty", "insufficient_data"),
          "an empty transcript should report insufficient_data");
  Require(context.script->generate_calls.load() == 0,
          "an empty transcript must not call the model");
  const auto document_id = context.recorder->DocumentIdForCall("call-empty");
  Require(document_id.has_value(), "the empty meeting should exist");
  const auto loaded = context.repository->LoadDocument(*document_id);
  Require(loaded.document.has_value(), "the empty meeting should load");
  document::MeetingDocument parsed;
  Require(document::ParseMeetingDocument(loaded.document->raw_snapshot_json, &parsed, nullptr),
          "the empty meeting should parse");
  Require(parsed.summary.has_value() &&
              parsed.summary->value(QStringLiteral("key_points")).toArray().isEmpty() &&
              parsed.summary->value(QStringLiteral("tasks")).toArray().isEmpty(),
          "the empty summary should be an explicit, empty format-2 summary");
}

void TestCancellationDoesNotAttachAPartialSummaryAndRestartWorks() {
  TestContext context;
  {
    std::lock_guard lock(context.script->mutex);
    context.script->mode = EngineScript::Mode::kBlock;
  }
  Require(Publish(*context.host, call::kCallStateTopic, RunningEvent("call-cancel")),
          "the running event should publish");
  Require(Publish(*context.host, call::kTranscriptPhraseTopic,
                  PhraseEvent("call-cancel", "call-cancel:host#1:0:1000", "first")),
          "the phrase should publish");
  Require(Publish(*context.host, call::kCallStateTopic, IdleEvent("call-cancel")),
          "the idle event should publish");
  {
    std::unique_lock lock(context.script->mutex);
    Require(context.script->condition.wait_for(lock, std::chrono::seconds(5),
                                               [&] { return context.script->started; }),
            "the blocking summary engine should start");
  }

  Require(Publish(*context.host, prompter::kSummaryCommandTopic,
                  QJsonObject{{QStringLiteral("action"), QStringLiteral("cancel")},
                              {QStringLiteral("call_id"), QStringLiteral("call-cancel")}}),
          "the cancel command should publish");
  Require(context.capture.WaitForState("call-cancel", "cancelled"),
          "the cancelled summary run should publish its cancelled state");
  {
    const auto document_id = context.recorder->DocumentIdForCall("call-cancel");
    Require(document_id.has_value(), "the meeting should still exist after cancellation");
    const auto loaded = context.repository->LoadDocument(*document_id);
    Require(loaded.document.has_value(), "the meeting should load after cancellation");
    document::MeetingDocument parsed;
    Require(document::ParseMeetingDocument(loaded.document->raw_snapshot_json, &parsed, nullptr),
            "the meeting should parse after cancellation");
    Require(!parsed.summary.has_value(),
            "a cancelled run must not attach a partial summary to the meeting");
  }

  {
    std::lock_guard lock(context.script->mutex);
    context.script->mode = EngineScript::Mode::kSummary;
    context.script->started = false;
    context.script->cancelled = false;
  }
  Require(Publish(*context.host, prompter::kSummaryCommandTopic,
                  QJsonObject{{QStringLiteral("action"), QStringLiteral("summarize")},
                              {QStringLiteral("call_id"), QStringLiteral("call-cancel")}}),
          "the restart command should publish");
  Require(context.capture.WaitForState("call-cancel", "completed"),
          "the restarted summary run should complete");
  const auto document_id = context.recorder->DocumentIdForCall("call-cancel");
  Require(document_id.has_value(), "the restarted meeting should exist");
  const auto loaded = context.repository->LoadDocument(*document_id);
  Require(loaded.document.has_value(), "the restarted meeting should load");
  document::MeetingDocument parsed;
  Require(document::ParseMeetingDocument(loaded.document->raw_snapshot_json, &parsed, nullptr),
          "the restarted meeting should parse");
  Require(parsed.summary.has_value(), "the restarted run should attach its summary");
}

}  // namespace

int main() {
  TestSummaryGenerationAttachesLeafAndOverview();
  TestEmptyTranscriptIsHonestNoDataWithoutModel();
  TestCancellationDoesNotAttachAPartialSummaryAndRestartWorks();
  std::cout << "meeting summary plugin tests passed\n";
  return EXIT_SUCCESS;
}
