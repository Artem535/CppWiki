#include "plugins/live_prompter/live_prompter_plugin.h"

#include <QApplication>
#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QListWidget>
#include <QListWidgetItem>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "call/call_events.h"
#include "plugins/executor.h"
#include "plugins/host.h"
#include "plugins/live_prompter/prompter_panel.h"
#include "prompter/prompter_engine.h"
#include "prompter/prompter_events.h"
#include "prompter/prompter_pipeline.h"

namespace {

namespace call = cppwiki::call;
namespace plugins = cppwiki::plugins;
namespace prompter = cppwiki::prompter;

constexpr std::string_view kLiveManifest = R"json({
  "id": "cppwiki.meeting.prompter",
  "name": "Live meeting prompter",
  "version": "0.1.0",
  "api_version": 1,
  "min_platform_version": "0.1.0",
  "kind": "view",
  "contributes": [
    { "slot": "page.side-panel", "id": "prompter", "title": "Live prompter",
      "surface": "native" }
  ],
  "permissions": {
    "events": {
      "publish": ["meeting.prompter.hint.v1"],
      "subscribe": ["meeting.call.state.v1", "meeting.transcript.phrase.v1",
                     "meeting.prompter.command.v1"]
    }
  }
})json";

void Require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

struct LiveEngineScript {
  std::mutex mutex;
  std::condition_variable condition;
  bool block = false;
  bool started = false;
  bool cancelled = false;
  std::atomic<int> calls{0};
};

class ScriptedLiveEngine final : public prompter::PrompterEngine {
 public:
  explicit ScriptedLiveEngine(std::shared_ptr<LiveEngineScript> script)
      : script_(std::move(script)) {}

  auto generate(const QString&, const QByteArray& payload, const QByteArray&) -> QJsonValue override {
    ++script_->calls;
    {
      std::unique_lock lock(script_->mutex);
      script_->started = true;
      script_->condition.notify_all();
      if (script_->block) {
        script_->condition.wait(lock, [this] { return script_->cancelled; });
        throw prompter::PipelineError("cancelled");
      }
    }
    const auto input = QJsonDocument::fromJson(payload).object();
    const auto utterances = input.value(QStringLiteral("utterances")).toArray();
    if (utterances.isEmpty()) {
      return QJsonObject{{QStringLiteral("key_points"), QJsonArray{}}};
    }
    const auto id = utterances.first().toObject().value(QStringLiteral("id")).toString();
    return QJsonObject{
        {QStringLiteral("key_points"),
         QJsonArray{QJsonObject{
             {QStringLiteral("text"), QStringLiteral("Hint ") + id},
             {QStringLiteral("evidence_ids"), QJsonArray{id}},
         }}},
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
  std::shared_ptr<LiveEngineScript> script_;
};

struct HintCapture {
  std::mutex mutex;
  std::condition_variable condition;
  std::vector<QJsonObject> events;

  void OnHint(std::string_view payload) {
    const auto parsed = QJsonDocument::fromJson(
        QByteArray(payload.data(), static_cast<qsizetype>(payload.size())));
    if (!parsed.isObject()) {
      return;
    }
    {
      std::lock_guard lock(mutex);
      events.push_back(parsed.object());
    }
    condition.notify_all();
  }

  auto WaitForHintText(const QString& text) -> bool {
    std::unique_lock lock(mutex);
    return condition.wait_for(lock, std::chrono::seconds(5), [&] {
      for (const auto& event : events) {
        for (const auto& hint : event.value(QStringLiteral("hints")).toArray()) {
          if (hint.toObject().value(QStringLiteral("text")).toString() == text) {
            return true;
          }
        }
      }
      return false;
    });
  }

  auto Generations() -> std::vector<qint64> {
    std::lock_guard lock(mutex);
    std::vector<qint64> values;
    for (const auto& event : events) {
      values.push_back(event.value(QStringLiteral("generation")).toInteger());
    }
    return values;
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
  };
}

auto RunningEvent(const std::string& call_id) -> QJsonObject {
  return QJsonObject{
      {QStringLiteral("call_id"), QString::fromStdString(call_id)},
      {QStringLiteral("state"), QStringLiteral("running")},
  };
}

class FakeViewContext final : public plugins::IViewContext {
 public:
  [[nodiscard]] auto PluginId() const -> std::string_view override {
    return "cppwiki.meeting.prompter";
  }
  [[nodiscard]] auto ContributionId() const -> std::string_view override {
    return "prompter";
  }
  [[nodiscard]] auto ThemeToken(std::string_view) const -> std::string override {
    return {};
  }
  auto RunCommand(std::string_view, std::string_view) -> bool override {
    return false;
  }
  auto SetSurface(const plugins::SurfaceNode&) -> bool override {
    return false;
  }
};

struct LiveTestContext {
  plugins::InlineExecutor executor_;
  std::shared_ptr<LiveEngineScript> script;
  HintCapture hints;
  std::unique_ptr<plugins::PluginHost> host;
  plugins::LivePrompterPlugin* plugin = nullptr;
  QWidget* view = nullptr;

  explicit LiveTestContext(plugins::LivePrompterPluginDependencies dependencies) {
    script = std::make_shared<LiveEngineScript>();
    dependencies.engine_factory = [script = script]() {
      return std::make_unique<ScriptedLiveEngine>(script);
    };
    host = std::make_unique<plugins::PluginHost>(executor_, plugins::PlatformServices{});
    const auto error = host->Register(
        kLiveManifest, plugins::PluginTier::kNative,
        [this, dependencies = std::move(dependencies)]() mutable
            -> std::unique_ptr<plugins::IPlugin> {
          auto instance = std::make_unique<plugins::LivePrompterPlugin>(std::move(dependencies));
          plugin = instance.get();
          return instance;
        });
    Require(error.empty(), "the live prompter plugin should register: " + error);
    host->Bus().Subscribe(prompter::kPrompterHintTopic,
                          [this](std::string_view payload) { hints.OnHint(payload); });
    host->LoadAll();
    host->StartAll();
    Require(host->State("cppwiki.meeting.prompter") == plugins::PluginState::kStarted,
            "the live prompter plugin should start");
    FakeViewContext context;
    Require(host->Ui().Activate("cppwiki.meeting.prompter", "prompter", context),
            "the live prompter view should activate");
    const auto* record = host->Ui().Find("cppwiki.meeting.prompter", "prompter");
    Require(record != nullptr && record->view != nullptr, "the live prompter view should exist");
    view = record->view;
  }

  ~LiveTestContext() {
    if (host) {
      host->StopAll();
    }
    delete view;
  }
};

void TestLiveHintsAndPanelRender() {
  plugins::LivePrompterPluginDependencies dependencies;
  dependencies.batch_size = 1;
  dependencies.batch_delay = std::chrono::milliseconds(5);
  LiveTestContext context(std::move(dependencies));
  Require(Publish(*context.host, call::kCallStateTopic, RunningEvent("call-live-1")),
          "the running event should publish");
  Require(Publish(*context.host, call::kTranscriptPhraseTopic,
                  PhraseEvent("call-live-1", "call-live-1:host#1:0:1000", "first")),
          "the first phrase should publish");
  Require(context.hints.WaitForHintText("Hint call-live-1:host#1:0:1000"),
          "the live prompter should publish a hint");
  Require(context.plugin != nullptr && context.plugin->Hints().size() == 1,
          "the live prompter should keep the hint");
  Require(context.plugin->Hints().front().evidence_ids ==
              QStringList{QStringLiteral("call-live-1:host#1:0:1000")},
          "the hint should carry its evidence id");

  auto* panel = dynamic_cast<plugins::PrompterPanel*>(context.view);
  Require(panel != nullptr, "the view should be a prompter panel");
  panel->Refresh();
  auto* list = panel->findChild<QListWidget*>(QStringLiteral("prompter-hints"));
  Require(list != nullptr && list->count() == 1 &&
              list->item(0)->text() == QStringLiteral("Hint call-live-1:host#1:0:1000"),
          "the panel should render the live hint");

  Require(Publish(*context.host, call::kTranscriptPhraseTopic,
                  PhraseEvent("call-live-1", "call-live-1:host#1:1000:2000", "second")),
          "the second phrase should publish");
  Require(context.hints.WaitForHintText("Hint call-live-1:host#1:1000:2000"),
          "the second hint should publish");
  const auto generations = context.hints.Generations();
  Require(generations.size() >= 2 && generations.back() > generations.front(),
          "each live-prompter run should advance its generation id");
  Require(context.plugin->Hints().size() == 2,
          "live hints should accumulate across runs");
}

void TestBoundedQueueDropsOldestWithoutBlockingPublisher() {
  plugins::LivePrompterPluginDependencies dependencies;
  dependencies.queue_capacity = 2;
  dependencies.batch_size = 100;
  dependencies.batch_delay = std::chrono::seconds(2);
  LiveTestContext context(std::move(dependencies));
  Require(Publish(*context.host, call::kCallStateTopic, RunningEvent("call-queue")),
          "the running event should publish");
  for (int index = 0; index < 5; ++index) {
    Require(Publish(*context.host, call::kTranscriptPhraseTopic,
                    PhraseEvent("call-queue",
                                "call-queue:host#1:" + std::to_string(index * 1000) + ":" +
                                    std::to_string((index + 1) * 1000),
                                "phrase " + std::to_string(index))),
            "the phrase should publish");
  }
  Require(context.plugin->DroppedPhraseCount() == 3,
          "the bounded queue should drop the oldest phrases and count them");
  Require(context.script->calls.load() == 0,
          "a delayed batch should not reach the model while phrases are only queued");
  Require(Publish(*context.host, call::kCallStateTopic,
                  QJsonObject{{QStringLiteral("call_id"), QStringLiteral("call-queue")},
                              {QStringLiteral("state"), QStringLiteral("idle")}}),
          "the idle event should flush the pending batch");
  Require(context.hints.WaitForHintText("Hint call-queue:host#1:3000:4000"),
          "dropped phrases should not stop the retained batch from producing a hint");
  Require(context.plugin->Hints().size() == 1,
          "the retained batch should produce one live hint");
}

void TestBlockedModelDoesNotBlockPhrasePublication() {
  plugins::LivePrompterPluginDependencies dependencies;
  dependencies.batch_size = 1;
  dependencies.batch_delay = std::chrono::milliseconds(0);
  {
    LiveTestContext context(std::move(dependencies));
    {
      std::lock_guard lock(context.script->mutex);
      context.script->block = true;
    }
    Require(Publish(*context.host, call::kCallStateTopic, RunningEvent("call-blocking")),
            "the running event should publish");
    Require(Publish(*context.host, call::kTranscriptPhraseTopic,
                    PhraseEvent("call-blocking", "call-blocking:host#1:0:1000", "first")),
            "the first phrase should publish");
    {
      std::unique_lock lock(context.script->mutex);
      Require(context.script->condition.wait_for(lock, std::chrono::seconds(5),
                                                 [&] { return context.script->started; }),
              "the model call should start");
    }
    const auto start = std::chrono::steady_clock::now();
    Require(Publish(*context.host, call::kTranscriptPhraseTopic,
                    PhraseEvent("call-blocking", "call-blocking:host#1:1000:2000", "second")),
            "the second phrase should publish while the model is blocked");
    const auto elapsed = std::chrono::steady_clock::now() - start;
    Require(elapsed < std::chrono::milliseconds(200),
            "the transcript event handler should not wait for the model");
    Require(Publish(*context.host, prompter::kPrompterCommandTopic,
                    QJsonObject{{QStringLiteral("action"), QStringLiteral("reset")},
                                {QStringLiteral("call_id"), QStringLiteral("call-blocking")}}),
            "the reset command should publish");
    Require(context.plugin->ActiveCallId() == "call-blocking",
            "reset should keep the selected call id");
  }
}

}  // namespace

int main(int argc, char** argv) {
  qputenv("QT_QPA_PLATFORM", QByteArray("offscreen"));
  QApplication application(argc, argv);
  TestLiveHintsAndPanelRender();
  TestBoundedQueueDropsOldestWithoutBlockingPublisher();
  TestBlockedModelDoesNotBlockPhrasePublication();
  std::cout << "live prompter plugin tests passed\n";
  return EXIT_SUCCESS;
}
