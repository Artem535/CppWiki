#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "call/call_events.h"
#include "call/call_service.h"
#include "call/call_types.h"
#include "document/meeting_document_schema.h"
#include "fake_call_backends.h"
#include "meeting/meeting_recorder.h"
#include "plugins/call_service/call_service_plugin.h"
#include "plugins/executor.h"
#include "plugins/host.h"
#include "storage/file_document_repository.h"
#include "transcription/transcription_test_support.h"

namespace {

namespace call = cppwiki::call;
namespace document = cppwiki::document;
namespace meeting = cppwiki::meeting;
namespace plugins = cppwiki::plugins;
namespace storage = cppwiki::storage;
namespace transcription = cppwiki::transcription;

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

auto StartCommand() -> QJsonObject {
  QJsonObject command;
  command.insert(QStringLiteral("action"), QStringLiteral("start"));
  command.insert(QStringLiteral("url"), QStringLiteral("wss://call.example.test"));
  command.insert(QStringLiteral("token"), QStringLiteral("secret-token"));
  command.insert(QStringLiteral("input_device"), QStringLiteral("mic-1"));
  command.insert(QStringLiteral("host_name"), QStringLiteral("Dana"));
  command.insert(QStringLiteral("call_id"), QStringLiteral("call-integration-1"));
  command.insert(QStringLiteral("workspace_id"), QStringLiteral("engineering"));
  command.insert(QStringLiteral("meeting_title"), QStringLiteral("Weekly sync"));
  command.insert(QStringLiteral("sample_rate"), 48000);
  command.insert(QStringLiteral("stop_deadline_ms"), 2000);
  return command;
}

auto Publish(plugins::PluginHost& host, std::string_view topic, const QJsonObject& object) -> bool {
  const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
  return host.Bus().Publish(topic, std::string_view(bytes.constData(),
                                                    static_cast<std::size_t>(bytes.size()))) > 0;
}

void TestCallProducesMeetingDocument() {
  const auto directory =
      std::filesystem::temp_directory_path() / "cppwiki-meeting-call-integration-test";
  std::filesystem::remove_all(directory);
  auto repository = std::make_shared<storage::FileDocumentRepository>(
      storage::FileDocumentRepositoryOptions{.storage_directory = directory});

  plugins::InlineExecutor executor;
  plugins::PluginHost host(executor, plugins::PlatformServices{});
  call::testing::FakeCapture* capture = nullptr;
  call::testing::FakeTransport* transport = nullptr;
  plugins::CallServicePluginDependencies dependencies;
  dependencies.capture = [&]() {
    auto fake = std::make_unique<call::testing::FakeCapture>();
    capture = fake.get();
    return fake;
  };
  dependencies.transport = [&]() {
    auto fake = std::make_unique<call::testing::FakeTransport>();
    transport = fake.get();
    return fake;
  };
  dependencies.engine_factory = MakeEngineFactory();
  dependencies.default_stop_deadline = std::chrono::seconds(2);

  meeting::MeetingRecorder recorder(repository, "tester");
  Require(recorder.Attach(host.Bus()), "the meeting recorder should attach to the event bus");
  Require(plugins::RegisterCallServicePlugin(host, std::move(dependencies)).empty(),
          "the call service plugin should register");
  host.StartAll();
  Require(host.State("cppwiki.meeting.call") == plugins::PluginState::kStarted,
          "the call service plugin should start");

  Require(Publish(host, call::kCallCommandTopic, StartCommand()),
          "the start command should be accepted");
  Require(capture != nullptr && capture->started, "the call should open capture");
  Require(transport != nullptr && transport->joined, "the call should join the transport");

  capture->EmitAudio(transcription::testing::speech(400));
  transport->EmitParticipantJoined(call::ParticipantInfo{"p1", "Alice"});
  transport->EmitParticipantAudio("p1", transcription::testing::speech(400));

  QJsonObject stop;
  stop.insert(QStringLiteral("action"), QStringLiteral("stop"));
  Require(Publish(host, call::kCallCommandTopic, stop), "the stop command should be accepted");
  Require(!capture->started && !transport->joined, "the call should release its backends");

  const auto document_id = recorder.DocumentIdForCall("call-integration-1");
  Require(document_id.has_value(), "the call should have produced a meeting document");
  auto loaded = repository->LoadDocument(*document_id);
  Require(loaded.document.has_value(), "the meeting document should load");
  Require(loaded.document->metadata.kind == document::DocumentKind::kMeeting,
          "the document should have the meeting kind");
  Require(loaded.document->metadata.workspace_id == "engineering" &&
              loaded.document->metadata.title == "Weekly sync",
          "the meeting should carry its workspace and title");
  document::MeetingDocument parsed;
  Require(document::ParseMeetingDocument(loaded.document->raw_snapshot_json, &parsed, nullptr),
          "the persisted meeting should parse");
  Require(parsed.state == document::MeetingLifecycleState::kCompleted,
          "stopping the call should complete the meeting");
  Require(parsed.call_id == "call-integration-1", "the meeting should carry the call id");
  Require(parsed.phrases.size() == 2, "the call should persist both transcript phrases");
  bool host_phrase = false;
  bool participant_phrase = false;
  for (const auto& phrase : parsed.phrases) {
    Require(!phrase.evidence_id.empty(), "persisted phrases should have evidence ids");
    if (phrase.role == document::MeetingTrackRole::kHost && phrase.speaker_name == "Dana") {
      host_phrase = true;
    }
    if (phrase.role == document::MeetingTrackRole::kParticipant && phrase.speaker_name == "Alice") {
      participant_phrase = true;
    }
  }
  Require(host_phrase && participant_phrase,
          "host and participant phrases should persist with their roles and names");

  const auto definitions = repository->ListPropertyDefinitions("engineering");
  Require(!definitions.error, "meeting property definitions should list");
  const auto values = repository->ListPagePropertyValues("engineering", *document_id);
  Require(!values.error, "meeting property values should list");
  bool state_completed = false;
  bool source_call = false;
  for (const auto& definition : definitions.definitions) {
    for (const auto& value : values.values) {
      if (value.property_definition_id != definition.id) {
        continue;
      }
      if (definition.name == "State" && value.values == std::vector<std::string>{"completed"}) {
        state_completed = true;
      }
      if (definition.name == "Source call" &&
          value.values == std::vector<std::string>{"call-integration-1"}) {
        source_call = true;
      }
    }
  }
  Require(state_completed && source_call,
          "the meeting properties should mirror the completed call");

  const auto reopened = std::make_shared<storage::FileDocumentRepository>(
      storage::FileDocumentRepositoryOptions{.storage_directory = directory});
  const auto reloaded = reopened->LoadDocument(*document_id);
  Require(reloaded.document.has_value(), "the meeting document should survive a restart");
  document::MeetingDocument reloaded_meeting;
  Require(document::ParseMeetingDocument(reloaded.document->raw_snapshot_json, &reloaded_meeting,
                                         nullptr),
          "the reloaded meeting should parse");
  Require(reloaded_meeting.phrases.size() == 2 &&
              reloaded_meeting.phrases[0].evidence_id == parsed.phrases[0].evidence_id &&
              reloaded_meeting.phrases[1].evidence_id == parsed.phrases[1].evidence_id,
          "transcript phrases and evidence ids should be stable across a restart");

  recorder.Detach();
  host.StopAll();
  std::filesystem::remove_all(directory);
}

}  // namespace

int main() {
  TestCallProducesMeetingDocument();
  std::cout << "meeting call integration tests passed\n";
  return EXIT_SUCCESS;
}
