#include "plugins/call_service/call_service_plugin.h"

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "call/call_events.h"
#include "call/call_service.h"
#include "fake_call_backends.h"
#include "plugins/executor.h"
#include "plugins/host.h"
#include "transcription/transcription_test_support.h"

namespace {

namespace call = cppwiki::call;
namespace plugins = cppwiki::plugins;
namespace transcription = cppwiki::transcription;
using call::testing::FakeCapture;
using call::testing::FakeTransport;
using transcription::testing::speech;

void Require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

auto MakeEngineFactory() -> call::CallService::EngineFactory {
  return [](transcription::EngineCallbacks callbacks,
            std::string* error) -> std::shared_ptr<transcription::TranscriptionEngine> {
    (void)error;
    auto recognizer = std::make_shared<transcription::testing::FakeRecognizer>();
    transcription::TranscriptionEngine::VadFactory vad_factory = [] {
      return std::make_unique<transcription::testing::FakeVad>();
    };
    return std::make_shared<transcription::TranscriptionEngine>(
        std::move(vad_factory), std::move(recognizer), std::move(callbacks));
  };
}

auto JsonObject(std::string_view payload) -> QJsonObject {
  const auto parsed =
      QJsonDocument::fromJson(QByteArray(payload.data(), static_cast<qsizetype>(payload.size())));
  return parsed.isObject() ? parsed.object() : QJsonObject{};
}

class EventRecorder {
 public:
  struct StateEvent {
    std::string state;
    std::string error;
  };

  struct PhraseEvent {
    std::string call_id;
    std::string track_id;
    std::string role;
    std::string speaker;
    qint64 start_ms = 0;
    qint64 end_ms = 0;
    std::string text;
    std::string evidence_id;
  };

  void AddState(std::string_view payload) {
    const auto object = JsonObject(payload);
    std::lock_guard lock(mutex_);
    states_.push_back(StateEvent{
        .state = object.value(QStringLiteral("state")).toString().toStdString(),
        .error = object.value(QStringLiteral("error")).toString().toStdString(),
    });
  }

  void AddPhrase(std::string_view payload) {
    const auto object = JsonObject(payload);
    PhraseEvent phrase;
    phrase.call_id = object.value(QStringLiteral("call_id")).toString().toStdString();
    phrase.track_id = object.value(QStringLiteral("track_id")).toString().toStdString();
    phrase.role = object.value(QStringLiteral("role")).toString().toStdString();
    phrase.speaker = object.value(QStringLiteral("speaker_name")).toString().toStdString();
    phrase.start_ms = object.value(QStringLiteral("start_ms")).toInteger();
    phrase.end_ms = object.value(QStringLiteral("end_ms")).toInteger();
    phrase.text = object.value(QStringLiteral("text")).toString().toStdString();
    phrase.evidence_id = object.value(QStringLiteral("evidence_id")).toString().toStdString();
    std::lock_guard lock(mutex_);
    phrases_.push_back(std::move(phrase));
  }

  [[nodiscard]] auto States() -> std::vector<StateEvent> {
    std::lock_guard lock(mutex_);
    return states_;
  }

  [[nodiscard]] auto Phrases() -> std::vector<PhraseEvent> {
    std::lock_guard lock(mutex_);
    return phrases_;
  }

 private:
  std::mutex mutex_;
  std::vector<StateEvent> states_;
  std::vector<PhraseEvent> phrases_;
};

auto StartCommand(std::string_view token) -> QString {
  QJsonObject command;
  command.insert(QStringLiteral("action"), QStringLiteral("start"));
  command.insert(QStringLiteral("url"), QStringLiteral("wss://call.example.test"));
  command.insert(QStringLiteral("token"),
                 QString::fromUtf8(token.data(), static_cast<qsizetype>(token.size())));
  command.insert(QStringLiteral("call_id"), QStringLiteral("call-plugin-1"));
  command.insert(QStringLiteral("host_name"), QStringLiteral("Dana"));
  command.insert(QStringLiteral("input_device"), QStringLiteral("mic-1"));
  command.insert(QStringLiteral("sample_rate"), 48000);
  command.insert(QStringLiteral("stop_deadline_ms"), 2000);
  return QString::fromUtf8(QJsonDocument(command).toJson(QJsonDocument::Compact));
}

auto PublishCommand(plugins::PluginHost& host, const QString& payload) -> bool {
  const auto bytes = payload.toUtf8();
  return host.Bus().Publish(
             call::kCallCommandTopic,
             std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size()))) > 0;
}

struct PluginFixture {
  PluginFixture() {
    dependencies.capture = [this]() {
      auto capture = std::make_unique<FakeCapture>();
      capture_ptr = capture.get();
      return capture;
    };
    dependencies.transport = [this]() {
      auto transport = std::make_unique<FakeTransport>();
      transport_ptr = transport.get();
      return transport;
    };
    dependencies.engine_factory = MakeEngineFactory();
    dependencies.default_stop_deadline = std::chrono::seconds(2);
  }

  void StartHost() {
    const auto error = plugins::RegisterCallServicePlugin(host, std::move(dependencies));
    Require(error.empty(), "plugin registration should succeed: " + error);
    host.StartAll();
    Require(host.State("cppwiki.meeting.call") == plugins::PluginState::kStarted,
            "plugin should start");
  }

  plugins::InlineExecutor executor;
  plugins::PluginHost host{executor, plugins::PlatformServices{}};
  plugins::CallServicePluginDependencies dependencies;
  FakeCapture* capture_ptr = nullptr;
  FakeTransport* transport_ptr = nullptr;
};

void TestCommandLifecyclePublishesPhraseEvents() {
  PluginFixture fixture;
  EventRecorder recorder;
  const auto state_subscription = fixture.host.Bus().Subscribe(
      call::kCallStateTopic, [&](std::string_view payload) { recorder.AddState(payload); });
  const auto phrase_subscription = fixture.host.Bus().Subscribe(
      call::kTranscriptPhraseTopic, [&](std::string_view payload) { recorder.AddPhrase(payload); });
  fixture.StartHost();

  Require(PublishCommand(fixture.host, StartCommand("secret-token")),
          "start command should reach the plugin");
  Require(fixture.capture_ptr != nullptr && fixture.capture_ptr->started,
          "the plugin should start capture");
  Require(fixture.transport_ptr != nullptr && fixture.transport_ptr->joined,
          "the plugin should join the call transport");
  Require(fixture.transport_ptr->join_token == "secret-token",
          "the transport should receive the token from the command");

  fixture.capture_ptr->EmitAudio(speech(400));
  fixture.transport_ptr->EmitParticipantJoined(call::ParticipantInfo{"p1", "Alice"});
  fixture.transport_ptr->EmitParticipantAudio("p1", speech(400));

  QJsonObject stop;
  stop.insert(QStringLiteral("action"), QStringLiteral("stop"));
  Require(PublishCommand(fixture.host,
                         QString::fromUtf8(QJsonDocument(stop).toJson(QJsonDocument::Compact))),
          "stop command should reach the plugin");

  const auto phrases = recorder.Phrases();
  Require(phrases.size() == 2, "two tracks should produce two phrase events");
  bool host_phrase = false;
  bool participant_phrase = false;
  for (const auto& phrase : phrases) {
    Require(phrase.call_id == "call-plugin-1", "phrase event should carry the call id");
    Require(!phrase.track_id.empty(), "phrase event should carry a track id");
    Require(!phrase.text.empty(), "phrase event should carry text");
    Require(!phrase.evidence_id.empty(), "phrase event should carry an evidence id");
    Require(phrase.start_ms >= 0 && phrase.end_ms >= phrase.start_ms,
            "phrase timestamps should be ordered");
    if (phrase.role == "host") {
      host_phrase = true;
      Require(phrase.speaker == "Dana", "host phrase should carry the host name");
    } else if (phrase.role == "participant") {
      participant_phrase = true;
      Require(phrase.speaker == "Alice", "participant phrase should carry its name");
    } else {
      Require(false, "phrase role should be host or participant");
    }
  }
  Require(host_phrase && participant_phrase, "both roles should be published");

  const auto states = recorder.States();
  bool running = false;
  bool idle = false;
  for (const auto& state : states) {
    running = running || state.state == "running";
    idle = idle || state.state == "idle";
  }
  Require(running && idle, "state events should report running and idle");

  Require(!fixture.capture_ptr->started && !fixture.transport_ptr->joined,
          "stop command should release capture and transport");
  fixture.host.Bus().Unsubscribe(state_subscription);
  fixture.host.Bus().Unsubscribe(phrase_subscription);
  fixture.host.StopAll();
}

void TestInvalidStartPublishesFailureState() {
  PluginFixture fixture;
  EventRecorder recorder;
  const auto state_subscription = fixture.host.Bus().Subscribe(
      call::kCallStateTopic, [&](std::string_view payload) { recorder.AddState(payload); });
  fixture.StartHost();

  Require(PublishCommand(fixture.host, StartCommand("")), "start command should reach the plugin");
  const auto states = recorder.States();
  bool failed = false;
  for (const auto& state : states) {
    if (state.state == "failed") {
      failed = true;
      Require(!state.error.empty(), "failure event should carry a user-readable error");
    }
  }
  Require(failed, "invalid start should publish a failed state");
  Require(fixture.host.State("cppwiki.meeting.call") == plugins::PluginState::kStarted,
          "a failed call must leave the plugin running");
  Require(fixture.capture_ptr != nullptr && !fixture.capture_ptr->started,
          "no capture should stay open after a failed start");
  fixture.host.Bus().Unsubscribe(state_subscription);
  fixture.host.StopAll();
}

void TestHostStopStopsAnActiveCall() {
  PluginFixture fixture;
  EventRecorder recorder;
  const auto state_subscription = fixture.host.Bus().Subscribe(
      call::kCallStateTopic, [&](std::string_view payload) { recorder.AddState(payload); });
  fixture.StartHost();
  Require(PublishCommand(fixture.host, StartCommand("secret-token")),
          "start command should reach the plugin");
  Require(fixture.capture_ptr != nullptr && fixture.capture_ptr->started,
          "the call should be active before host stop");

  fixture.host.StopAll();
  Require(fixture.host.State("cppwiki.meeting.call") == plugins::PluginState::kStopped,
          "host stop should stop the plugin");
  const auto states = recorder.States();
  bool idle = false;
  for (const auto& state : states) {
    idle = idle || state.state == "idle";
  }
  Require(idle, "stopping the plugin should stop its active call");
  fixture.host.Bus().Unsubscribe(state_subscription);
}

}  // namespace

int main() {
  TestCommandLifecyclePublishesPhraseEvents();
  TestInvalidStartPublishesFailureState();
  TestHostStopStopsAnActiveCall();
  std::cout << "call service plugin tests passed\n";
  return 0;
}
