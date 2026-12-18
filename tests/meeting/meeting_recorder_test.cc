#include "meeting/meeting_recorder.h"

#include <QJsonArray>
#include <QJsonObject>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "document/document_kind_registry.h"
#include "document/meeting_document_schema.h"
#include "knowledge/knowledge_record.h"
#include "storage/file_document_repository.h"

namespace {

namespace document = cppwiki::document;
namespace knowledge = cppwiki::knowledge;
namespace meeting = cppwiki::meeting;
namespace storage = cppwiki::storage;

void Require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

auto MakeTempDirectory(std::string_view name) -> std::filesystem::path {
  const auto path = std::filesystem::temp_directory_path() / std::string(name);
  std::filesystem::remove_all(path);
  return path;
}

auto MakePhrase(std::string evidence_id, std::string track_id, document::MeetingTrackRole role,
                std::string speaker, std::int64_t start_ms, std::int64_t end_ms, std::string text)
    -> document::MeetingTranscriptPhrase {
  return document::MeetingTranscriptPhrase{
      .evidence_id = std::move(evidence_id),
      .track_id = std::move(track_id),
      .role = role,
      .speaker_name = std::move(speaker),
      .start_ms = start_ms,
      .end_ms = end_ms,
      .text = std::move(text),
  };
}

auto MakeRecorderSummary() -> QJsonObject {
  return QJsonObject{
      {QStringLiteral("format"), 2},
      {QStringLiteral("overview"),
       QJsonObject{
           {QStringLiteral("text"), QStringLiteral("Discussed the plan.")},
           {QStringLiteral("evidence_ids"), QJsonArray{QStringLiteral("e-1")}},
       }},
      {QStringLiteral("key_points"),
       QJsonArray{QJsonObject{
           {QStringLiteral("text"), QStringLiteral("Plan approved")},
           {QStringLiteral("evidence_ids"), QJsonArray{QStringLiteral("e-1")}},
       }}},
      {QStringLiteral("tasks"), QJsonArray{}},
      {QStringLiteral("open_questions"), QJsonArray{}},
  };
}

auto FindDefinition(const std::vector<knowledge::PropertyDefinition>& definitions,
                    std::string_view name) -> const knowledge::PropertyDefinition* {
  for (const auto& definition : definitions) {
    if (definition.name == name) {
      return &definition;
    }
  }
  return nullptr;
}

auto FindValue(const std::vector<knowledge::PagePropertyValue>& values,
               std::string_view definition_id) -> const knowledge::PagePropertyValue* {
  for (const auto& value : values) {
    if (value.property_definition_id == definition_id) {
      return &value;
    }
  }
  return nullptr;
}

auto ParseDocument(const storage::DocumentRecord& record) -> document::MeetingDocument {
  document::MeetingDocument parsed;
  Require(document::ParseMeetingDocument(record.raw_snapshot_json, &parsed, nullptr),
          "the persisted meeting snapshot should parse");
  return parsed;
}

void TestMeetingRecorderPersistsMeetingDocumentAndProperties() {
  const auto directory = MakeTempDirectory("cppwiki-meeting-recorder-test");
  const auto repository = std::make_shared<storage::FileDocumentRepository>(
      storage::FileDocumentRepositoryOptions{.storage_directory = directory});

  int clock_tick = 0;
  const auto clock = [&clock_tick]() {
    return "2026-12-18T10:00:0" + std::to_string(clock_tick++) + ".000Z";
  };
  meeting::MeetingRecorder recorder(repository, "tester", clock);

  std::string error;
  Require(recorder.BeginCall(
              {.call_id = "call-1", .workspace_id = "engineering", .title = "Weekly sync"}, &error),
          "the meeting record should be created: " + error);
  const auto document_id = recorder.DocumentIdForCall("call-1");
  Require(document_id.has_value(), "the recorder should map the call to its document");
  Require(recorder.DocumentIdForCall("unknown").has_value() == false,
          "an unknown call should not have a document");

  auto loaded = repository->LoadDocument(*document_id);
  Require(loaded.document.has_value(), "the meeting document should load");
  Require(loaded.document->metadata.kind == document::DocumentKind::kMeeting,
          "the document should have the meeting kind");
  Require(loaded.document->metadata.title == "Weekly sync" &&
              loaded.document->metadata.workspace_id == "engineering",
          "the document metadata should carry title and workspace");
  Require(loaded.document->metadata.content_version == 1,
          "the initial record should have content version 1");
  auto parsed = ParseDocument(*loaded.document);
  Require(parsed.state == document::MeetingLifecycleState::kRecording &&
              parsed.call_id == "call-1" && parsed.started_at == "2026-12-18T10:00:00.000Z",
          "the initial snapshot should be a recording meeting with the start time");
  Require(parsed.ended_at == std::nullopt, "a recording meeting should have no end time");

  const auto definitions = repository->ListPropertyDefinitions("engineering");
  Require(!definitions.error && definitions.definitions.size() == 5,
          "the meeting should create its five typed properties");
  const auto* participants = FindDefinition(definitions.definitions, "Participants");
  const auto* start_time = FindDefinition(definitions.definitions, "Start time");
  const auto* end_time = FindDefinition(definitions.definitions, "End time");
  const auto* state = FindDefinition(definitions.definitions, "State");
  const auto* source_call = FindDefinition(definitions.definitions, "Source call");
  Require(
      participants != nullptr && participants->value_kind == knowledge::PropertyValueKind::kTags,
      "Participants should be a tags property");
  Require(start_time != nullptr && start_time->value_kind == knowledge::PropertyValueKind::kDate &&
              end_time != nullptr && end_time->value_kind == knowledge::PropertyValueKind::kDate,
          "start and end should be date properties");
  Require(state != nullptr && state->value_kind == knowledge::PropertyValueKind::kSelect &&
              state->options == std::vector<std::string>{"recording", "completed", "failed"},
          "State should be a select with the lifecycle options");
  Require(source_call != nullptr && source_call->value_kind == knowledge::PropertyValueKind::kText,
          "Source call should be a text property");

  auto values = repository->ListPagePropertyValues("engineering", *document_id);
  Require(!values.error, "meeting property values should list");
  const auto* start_value = FindValue(values.values, start_time->id);
  Require(start_value != nullptr &&
              start_value->values == std::vector<std::string>{"2026-12-18T10:00:00.000Z"},
          "Start time should be seeded from the meeting start");
  const auto* state_value = FindValue(values.values, state->id);
  Require(state_value != nullptr && state_value->values == std::vector<std::string>{"recording"},
          "State should start as recording");
  const auto* source_value = FindValue(values.values, source_call->id);
  Require(source_value != nullptr && source_value->values == std::vector<std::string>{"call-1"},
          "Source call should hold the call id");
  Require(FindValue(values.values, end_time->id) == nullptr,
          "a recording meeting should not have an end-time value");

  Require(recorder.AppendPhrase("call-1",
                                MakePhrase("e-2", "host#1", document::MeetingTrackRole::kHost,
                                           "Dana", 3000, 4000, "second"),
                                &error),
          "the host phrase should be appended: " + error);
  Require(
      recorder.AppendPhrase("call-1",
                            MakePhrase("e-1", "alice#2", document::MeetingTrackRole::kParticipant,
                                       "Alice", 1000, 2000, "first"),
                            &error),
      "the participant phrase should be appended: " + error);
  Require(
      recorder.AppendPhrase("call-1",
                            MakePhrase("e-1", "alice#2", document::MeetingTrackRole::kParticipant,
                                       "Alice", 1000, 2000, "first"),
                            &error),
      "re-appending the same evidence id should be idempotent");
  loaded = repository->LoadDocument(*document_id);
  Require(loaded.document.has_value(), "the updated meeting should load");
  parsed = ParseDocument(*loaded.document);
  Require(parsed.phrases.size() == 2, "duplicate evidence ids should not create extra phrases");
  Require(parsed.phrases[0].evidence_id == "e-1" && parsed.phrases[1].evidence_id == "e-2",
          "the transcript should be stored in chronological order");
  Require(loaded.document->metadata.content_version > 1,
          "updating the meeting should advance its content version");
  values = repository->ListPagePropertyValues("engineering", *document_id);
  const auto* participants_value = FindValue(values.values, participants->id);
  Require(participants_value != nullptr &&
              participants_value->values == std::vector<std::string>{"Alice", "Dana"},
          "participants should be derived from the transcript");

  Require(!recorder.SetSummary("call-1", MakeRecorderSummary(), &error),
          "a summary should not attach to a recording meeting");
  Require(recorder.SetState("call-1", document::MeetingLifecycleState::kCompleted, {}, &error),
          "the meeting should complete: " + error);
  loaded = repository->LoadDocument(*document_id);
  Require(loaded.document.has_value(), "the completed meeting should load");
  parsed = ParseDocument(*loaded.document);
  Require(parsed.state == document::MeetingLifecycleState::kCompleted && parsed.ended_at,
          "the completed meeting should have an end time");
  values = repository->ListPagePropertyValues("engineering", *document_id);
  const auto* completed_value = FindValue(values.values, state->id);
  Require(completed_value != nullptr &&
              completed_value->values == std::vector<std::string>{"completed"},
          "the State property should be completed");
  const auto* end_value = FindValue(values.values, end_time->id);
  Require(end_value != nullptr && !end_value->values.empty(),
          "the End time property should be set when the meeting completes");
  Require(values.values.size() >= 5, "all meeting properties should have values");

  Require(recorder.SetSummary("call-1", MakeRecorderSummary(), &error),
          "the completed meeting should accept a summary: " + error);
  loaded = repository->LoadDocument(*document_id);
  Require(loaded.document.has_value(), "the summarized meeting should load");
  parsed = ParseDocument(*loaded.document);
  Require(parsed.summary.has_value(), "the summary should be stored in the meeting document");
  Require(recorder.DocumentIdForCall("call-1").has_value(),
          "the meeting should remain mapped after its summary is attached");
  auto bad_summary = MakeRecorderSummary();
  auto overview = bad_summary.value(QStringLiteral("overview")).toObject();
  overview.insert(QStringLiteral("evidence_ids"), QJsonArray{QStringLiteral("missing")});
  bad_summary.insert(QStringLiteral("overview"), overview);
  Require(!recorder.SetSummary("call-1", bad_summary, &error) &&
              error.find("not in its transcript") != std::string::npos,
          "a summary with a foreign citation should be rejected");
  loaded = repository->LoadDocument(*document_id);
  parsed = ParseDocument(*loaded.document);
  Require(parsed.summary.has_value() && parsed.summary->value(QStringLiteral("overview"))
                                                .toObject()
                                                .value(QStringLiteral("text"))
                                                .toString() == "Discussed the plan.",
          "a rejected summary must not replace the stored one");

  // The task link is an ordinary PageRelation: a meeting is a normal page in its workspace.
  Require(repository
                  ->SaveRelationType(knowledge::RelationType{
                      .id = "rel-1",
                      .workspace_id = "engineering",
                      .name = "relates to",
                      .inverse_name = std::string("related from"),
                      .direction = knowledge::RelationDirection::kDirected,
                      .audit = knowledge::AuditMetadata{.created_at = "2026-12-18T10:00:00.000Z",
                                                        .updated_at = "2026-12-18T10:00:00.000Z",
                                                        .created_by = "tester",
                                                        .updated_by = "tester"},
                  })
                  .error == std::nullopt,
          "a relation type should save");
  Require(repository
                  ->SavePageRelation(knowledge::PageRelation{
                      .id = "edge-1",
                      .workspace_id = "engineering",
                      .relation_type_id = "rel-1",
                      .source_page_id = *document_id,
                      .target_page_id = "task-1",
                      .audit = knowledge::AuditMetadata{.created_at = "2026-12-18T10:00:00.000Z",
                                                        .updated_at = "2026-12-18T10:00:00.000Z",
                                                        .created_by = "tester",
                                                        .updated_by = "tester"},
                  })
                  .error == std::nullopt,
          "a meeting should be linkable to a task");
  const auto relations = repository->ListPageRelations("engineering", *document_id);
  Require(relations.relations.size() == 1 && relations.relations.front().target_page_id == "task-1",
          "the meeting-to-task relation should list from the meeting page");

  // Reopen the repository: the document, transcript and typed properties survive restart.
  const auto reopened = std::make_shared<storage::FileDocumentRepository>(
      storage::FileDocumentRepositoryOptions{.storage_directory = directory});
  const auto reloaded = reopened->LoadDocument(*document_id);
  Require(reloaded.document.has_value(), "the meeting document should survive a restart");
  const auto reloaded_meeting = ParseDocument(*reloaded.document);
  Require(reloaded_meeting.phrases.size() == 2 &&
              reloaded_meeting.phrases[0].evidence_id == "e-1" &&
              reloaded_meeting.phrases[1].evidence_id == "e-2",
          "transcript order and evidence ids should be stable across a reload");
  Require(document::FindMeetingPhraseByEvidenceId(reloaded_meeting, "e-2") != nullptr &&
              document::FindMeetingPhraseByEvidenceId(reloaded_meeting, "e-2")->text == "second",
          "a phrase should stay citable by its evidence id after reload");
  Require(reopened->ListPropertyDefinitions("engineering").definitions.size() == 5,
          "typed property definitions should survive a restart");

  std::filesystem::remove_all(directory);
}

}  // namespace

int main() {
  TestMeetingRecorderPersistsMeetingDocumentAndProperties();
  std::cout << "meeting recorder tests passed\n";
  return EXIT_SUCCESS;
}
