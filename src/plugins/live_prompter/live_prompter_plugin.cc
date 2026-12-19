#include "plugins/live_prompter/live_prompter_plugin.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <exception>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "call/call_events.h"
#include "plugins/api/services.h"
#include "plugins/host.h"
#include "prompter/live_points_pipeline.h"
#include "prompter/prompter_engine.h"
#include "prompter/prompter_events.h"

namespace cppwiki::plugins {
namespace {

constexpr std::string_view kPrompterManifest = R"json({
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

}  // namespace

struct LivePrompterPlugin::SharedState {
  mutable std::mutex mutex;
  std::condition_variable condition;
  std::deque<QJsonObject> pending;
  std::vector<PrompterHint> hints;
  std::string call_id;
  std::uint64_t dropped = 0;
  std::uint64_t generation = 0;
  bool stopping = false;
  bool flush_now = false;
  bool call_ended = true;
  std::chrono::steady_clock::time_point deadline{};
};

LivePrompterPlugin::LivePrompterPlugin(LivePrompterPluginDependencies dependencies)
    : dependencies_(std::move(dependencies)), state_(std::make_shared<SharedState>()) {
  dependencies_.queue_capacity = std::max<std::size_t>(1, dependencies_.queue_capacity);
  dependencies_.batch_size = std::max<std::size_t>(1, dependencies_.batch_size);
  dependencies_.max_hints = std::max<std::size_t>(1, dependencies_.max_hints);
}

LivePrompterPlugin::~LivePrompterPlugin() {
  Stop();
}

auto LivePrompterPlugin::Start(IPluginContext& context) -> bool {
  if (context_ != nullptr) {
    return true;
  }
  context_ = &context;
  runner_ = std::make_unique<prompter::GenerationRunner>(dependencies_.engine_factory);
  {
    std::lock_guard lock(state_->mutex);
    state_->stopping = false;
    state_->pending.clear();
    state_->hints.clear();
    state_->call_id.clear();
    state_->flush_now = false;
    state_->call_ended = true;
    state_->deadline = {};
    ++state_->generation;
  }
  phrase_subscription_ = context.Events().Subscribe(
      call::kTranscriptPhraseTopic, [this](std::string_view payload) { HandlePhrase(payload); });
  state_subscription_ = context.Events().Subscribe(
      call::kCallStateTopic, [this](std::string_view payload) { HandleState(payload); });
  command_subscription_ =
      context.Events().Subscribe(prompter::kPrompterCommandTopic,
                                  [this](std::string_view payload) { HandleCommand(payload); });
  if (phrase_subscription_ == 0 || state_subscription_ == 0 || command_subscription_ == 0) {
    Stop();
    return false;
  }
  batcher_ = std::thread([this] { BatcherLoop(); });
  return true;
}

void LivePrompterPlugin::Stop() {
  if (context_ != nullptr) {
    if (phrase_subscription_ != 0) {
      context_->Events().Unsubscribe(phrase_subscription_);
      phrase_subscription_ = 0;
    }
    if (state_subscription_ != 0) {
      context_->Events().Unsubscribe(state_subscription_);
      state_subscription_ = 0;
    }
    if (command_subscription_ != 0) {
      context_->Events().Unsubscribe(command_subscription_);
      command_subscription_ = 0;
    }
  }
  {
    std::lock_guard lock(state_->mutex);
    state_->stopping = true;
    state_->pending.clear();
    state_->flush_now = false;
    ++state_->generation;
  }
  state_->condition.notify_all();
  if (batcher_.joinable()) {
    batcher_.join();
  }
  if (runner_) {
    runner_->Cancel();
    runner_.reset();
  }
  {
    std::lock_guard lock(state_->mutex);
    state_->pending.clear();
    state_->hints.clear();
    state_->call_id.clear();
    state_->call_ended = true;
    state_->deadline = {};
  }
  context_ = nullptr;
}

auto LivePrompterPlugin::CreateView(IViewContext& context) -> QWidget* {
  (void)context;
  auto state = state_;
  return new PrompterPanel([state] {
    std::lock_guard lock(state->mutex);
    return state->hints;
  });
}

auto LivePrompterPlugin::Hints() const -> std::vector<PrompterHint> {
  std::lock_guard lock(state_->mutex);
  return state_->hints;
}

auto LivePrompterPlugin::DroppedPhraseCount() const -> std::uint64_t {
  std::lock_guard lock(state_->mutex);
  return state_->dropped;
}

auto LivePrompterPlugin::ActiveCallId() const -> std::string {
  std::lock_guard lock(state_->mutex);
  return state_->call_id;
}

void LivePrompterPlugin::BatcherLoop() {
  using Clock = std::chrono::steady_clock;
  for (;;) {
    std::vector<QJsonObject> batch;
    QStringList known_points;
    std::uint64_t run_generation = 0;
    std::string call_id;
    {
      std::unique_lock lock(state_->mutex);
      state_->condition.wait(lock, [this] { return state_->stopping || !state_->pending.empty(); });
      if (state_->stopping) {
        return;
      }
      while (!state_->stopping && !state_->flush_now &&
             state_->pending.size() < dependencies_.batch_size && state_->deadline > Clock::now()) {
        state_->condition.wait_until(lock, state_->deadline, [this] {
          return state_->stopping || state_->flush_now ||
                 state_->pending.size() >= dependencies_.batch_size;
        });
      }
      if (state_->stopping) {
        return;
      }
      while (!state_->pending.empty() && batch.size() < dependencies_.batch_size) {
        batch.push_back(std::move(state_->pending.front()));
        state_->pending.pop_front();
      }
      state_->flush_now = false;
      state_->deadline =
          state_->pending.empty() ? Clock::time_point{} : Clock::now() + dependencies_.batch_delay;
      if (batch.empty()) {
        continue;
      }
      call_id = state_->call_id;
      run_generation = ++state_->generation;
      known_points.reserve(static_cast<qsizetype>(state_->hints.size()));
      for (const auto& hint : state_->hints) {
        known_points.append(hint.text);
      }
    }

    if (!runner_) {
      continue;
    }
    auto job = [batch = std::move(batch), known_points = std::move(known_points)](
                   prompter::PrompterEngine& engine) -> QJsonValue {
      QJsonArray utterances;
      for (const auto& utterance : batch) {
        utterances.append(utterance);
      }
      prompter::Generate generate = [&engine](const QString& system, const QByteArray& payload,
                                              const QByteArray& schema) -> QJsonValue {
        return engine.generate(system, payload, schema);
      };
      return QJsonValue(prompter::processLivePoints(utterances, known_points, generate));
    };
    runner_->Start(std::move(job),
                   [this, call_id, run_generation](std::uint64_t, const QJsonValue& value,
                                                   const std::string& error) {
                     HandleResult(call_id, run_generation, value, error);
                   });
  }
}

void LivePrompterPlugin::HandlePhrase(std::string_view payload) {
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
  using Clock = std::chrono::steady_clock;
  {
    std::lock_guard lock(state_->mutex);
    if (state_->call_id != call_id) {
      state_->call_id = call_id;
      state_->hints.clear();
      state_->pending.clear();
      state_->flush_now = false;
      state_->deadline = {};
      state_->call_ended = false;
      ++state_->generation;
    }
    if (state_->call_ended) {
      return;
    }
    if (state_->pending.size() >= dependencies_.queue_capacity) {
      state_->pending.pop_front();
      ++state_->dropped;
    }
    if (state_->pending.empty()) {
      state_->deadline = Clock::now() + dependencies_.batch_delay;
    }
    state_->pending.push_back(std::move(utterance));
    if (state_->pending.size() >= dependencies_.batch_size) {
      state_->flush_now = true;
    }
  }
  state_->condition.notify_all();
}

void LivePrompterPlugin::HandleState(std::string_view payload) {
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
  bool cancel = false;
  {
    std::lock_guard lock(state_->mutex);
    if (state == "running") {
      state_->call_id = call_id;
      state_->hints.clear();
      state_->pending.clear();
      state_->flush_now = false;
      state_->deadline = {};
      state_->call_ended = false;
      ++state_->generation;
      cancel = true;
    } else if (state == "idle") {
      if (state_->call_id == call_id) {
        state_->call_ended = true;
        state_->flush_now = true;
      }
    } else if (state == "failed") {
      if (state_->call_id == call_id) {
        state_->call_ended = true;
        state_->pending.clear();
        state_->flush_now = false;
        ++state_->generation;
        cancel = true;
      }
    }
  }
  if (cancel && runner_) {
    runner_->Cancel();
  }
  state_->condition.notify_all();
}

void LivePrompterPlugin::HandleCommand(std::string_view payload) {
  const auto document =
      QJsonDocument::fromJson(QByteArray(payload.data(), static_cast<qsizetype>(payload.size())));
  if (!document.isObject()) {
    return;
  }
  const auto object = document.object();
  const auto action = object.value(QStringLiteral("action")).toString().toStdString();
  const auto call_id = object.value(QStringLiteral("call_id")).toString().toStdString();
  if (action != "cancel" && action != "reset") {
    return;
  }
  bool cancel = false;
  {
    std::lock_guard lock(state_->mutex);
    if (!call_id.empty() && state_->call_id != call_id) {
      return;
    }
    state_->pending.clear();
    state_->flush_now = false;
    ++state_->generation;
    if (action == "reset") {
      state_->hints.clear();
      state_->call_ended = true;
    }
    cancel = true;
  }
  if (cancel && runner_) {
    runner_->Cancel();
  }
  state_->condition.notify_all();
}

void LivePrompterPlugin::HandleResult(const std::string& call_id, std::uint64_t run_generation,
                                      const QJsonValue& value, const std::string& error) {
  if (!error.empty() || !value.isObject()) {
    return;
  }
  std::lock_guard lock(state_->mutex);
  if (state_->call_id != call_id || state_->generation != run_generation) {
    return;
  }
  const auto points = value.toObject().value(QStringLiteral("key_points")).toArray();
  for (const auto& point_value : points) {
    const auto point = point_value.toObject();
    const auto text = point.value(QStringLiteral("text")).toString().trimmed();
    if (text.isEmpty()) {
      continue;
    }
    const bool duplicate =
        std::any_of(state_->hints.begin(), state_->hints.end(),
                    [&text](const PrompterHint& hint) { return hint.text == text; });
    if (duplicate) {
      continue;
    }
    QStringList evidence_ids;
    for (const auto& id : point.value(QStringLiteral("evidence_ids")).toArray()) {
      if (id.isString()) {
        evidence_ids.append(id.toString());
      }
    }
    state_->hints.push_back(PrompterHint{.text = text, .evidence_ids = evidence_ids});
  }
  while (state_->hints.size() > dependencies_.max_hints) {
    state_->hints.erase(state_->hints.begin());
  }
  PublishHintsLocked(call_id, run_generation);
}

void LivePrompterPlugin::PublishHintsLocked(const std::string& call_id,
                                            std::uint64_t run_generation) {
  if (context_ == nullptr) {
    return;
  }
  QJsonArray hints;
  for (const auto& hint : state_->hints) {
    QJsonArray ids;
    for (const auto& id : hint.evidence_ids) {
      ids.append(id);
    }
    hints.append(QJsonObject{
        {QStringLiteral("text"), hint.text},
        {QStringLiteral("evidence_ids"), ids},
    });
  }
  QJsonObject payload{
      {QStringLiteral("call_id"), QString::fromStdString(call_id)},
      {QStringLiteral("generation"), static_cast<qint64>(run_generation)},
      {QStringLiteral("hints"), hints},
  };
  context_->Events().Publish(prompter::kPrompterHintTopic,
                             QJsonDocument(payload).toJson(QJsonDocument::Compact).toStdString());
}

auto RegisterLivePrompterPlugin(PluginHost& host, LivePrompterPluginDependencies dependencies)
    -> std::string {
  return host.Register(kPrompterManifest, PluginTier::kNative,
                       [dependencies = std::move(dependencies)]() mutable {
                         return std::make_unique<LivePrompterPlugin>(std::move(dependencies));
                       });
}

}  // namespace cppwiki::plugins
