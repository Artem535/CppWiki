#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#include "document/document_kind_registry.h"
#include "document/meeting_document_schema.h"

namespace {

namespace document = cppwiki::document;

void Require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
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

auto MakeValidMeeting() -> document::MeetingDocument {
  document::MeetingDocument meeting;
  meeting.title = "Weekly sync";
  meeting.call_id = "call-1";
  meeting.state = document::MeetingLifecycleState::kRecording;
  meeting.started_at = "2026-12-18T10:00:00.000Z";
  meeting.phrases = {
      MakePhrase("e-2", "alice#2", document::MeetingTrackRole::kParticipant, "Alice", 3000, 5000,
                 "second"),
      MakePhrase("e-1", "host#1", document::MeetingTrackRole::kHost, "Dana", 1000, 2500, "first"),
  };
  document::SortMeetingPhrases(&meeting.phrases);
  return meeting;
}

auto MakeValidMeetingJson() -> QJsonObject {
  return QJsonDocument::fromJson(document::SerializeMeetingDocument(MakeValidMeeting())).object();
}

auto ValidateObject(const QJsonObject& object) -> document::DocumentValidator::Result {
  return document::ValidateMeetingSnapshotJson(
      QJsonDocument(object).toJson(QJsonDocument::Compact));
}

void TestRoundTripPreservesPhrasesAndEvidenceIds() {
  auto meeting = MakeValidMeeting();
  const auto json = document::SerializeMeetingDocument(meeting);
  const auto validation = document::ValidateMeetingSnapshotJson(json);
  Require(!validation.error, "a valid meeting snapshot should validate");

  document::MeetingDocument parsed;
  std::string error;
  Require(document::ParseMeetingDocument(
              std::string_view(json.constData(), static_cast<std::size_t>(json.size())), &parsed,
              &error),
          "the serialized meeting should parse: " + error);
  Require(parsed.title == "Weekly sync" && parsed.call_id == "call-1",
          "title and call id should round-trip");
  Require(parsed.state == document::MeetingLifecycleState::kRecording, "state should round-trip");
  Require(parsed.phrases.size() == 2, "both phrases should round-trip");
  Require(parsed.phrases[0].evidence_id == "e-1" && parsed.phrases[1].evidence_id == "e-2",
          "phrases should stay in canonical order");
  Require(parsed.phrases[0].start_ms == 1000 && parsed.phrases[1].start_ms == 3000,
          "phrase times should round-trip");
  Require(document::FindMeetingPhraseByEvidenceId(parsed, "e-2") != nullptr &&
              document::FindMeetingPhraseByEvidenceId(parsed, "missing") == nullptr,
          "evidence ids should resolve to their phrase");

  const auto names = document::MeetingParticipantNames(parsed);
  Require(names == std::vector<std::string>{"Dana", "Alice"},
          "participant names should be distinct and in first-seen order");
  const auto plain = document::MeetingPlainTextFromSnapshot(json);
  Require(plain.find("Weekly sync") != std::string::npos &&
              plain.find("Dana: first") != std::string::npos &&
              plain.find("Alice: second") != std::string::npos,
          "plain text should include the title and every phrase");
}

void TestEmptyMeetingSnapshotIsValid() {
  const auto snapshot = document::MakeEmptyMeetingSnapshot("meeting-doc", "Empty meeting");
  const auto validation = document::ValidateMeetingSnapshotJson(snapshot);
  Require(!validation.error, "the empty meeting template should validate");
  document::MeetingDocument parsed;
  Require(document::ParseMeetingDocument(
              std::string_view(snapshot.constData(), static_cast<std::size_t>(snapshot.size())),
              &parsed, nullptr),
          "the empty meeting template should parse");
  Require(parsed.title == "Empty meeting" && parsed.call_id == "meeting-doc",
          "the empty template should carry the supplied identity");
  Require(parsed.phrases.empty(), "the empty template should have no phrases");
}

void TestValidatorRejectsMalformedMeetingAndTranscript() {
  {
    const auto result = document::ValidateMeetingSnapshotJson(QByteArray("{not json"));
    Require(result.error && result.error->code == document::ValidationErrorCode::kInvalidJson,
            "invalid JSON should be rejected");
  }
  {
    const auto result = document::ValidateMeetingSnapshotJson(QByteArray("[]"));
    Require(result.error && result.error->code == document::ValidationErrorCode::kInvalidRoot,
            "a non-object root should be rejected");
  }
  {
    auto object = MakeValidMeetingJson();
    object.remove(QStringLiteral("schema_version"));
    const auto result = ValidateObject(object);
    Require(
        result.error && result.error->code == document::ValidationErrorCode::kMissingSchemaVersion,
        "a missing schema version should be rejected");
  }
  {
    auto object = MakeValidMeetingJson();
    object.insert(QStringLiteral("schema_version"), 2);
    const auto result = ValidateObject(object);
    Require(result.error &&
                result.error->code == document::ValidationErrorCode::kUnsupportedSchemaVersion,
            "an unknown schema version should be rejected");
  }
  {
    auto object = MakeValidMeetingJson();
    auto meeting = object.value(QStringLiteral("meeting")).toObject();
    meeting.remove(QStringLiteral("call_id"));
    object.insert(QStringLiteral("meeting"), meeting);
    const auto result = ValidateObject(object);
    Require(result.error &&
                result.error->code == document::ValidationErrorCode::kInvalidMeetingMetadata,
            "a meeting without a call id should be rejected");
  }
  {
    auto object = MakeValidMeetingJson();
    auto meeting = object.value(QStringLiteral("meeting")).toObject();
    meeting.insert(QStringLiteral("state"), QStringLiteral("bogus"));
    object.insert(QStringLiteral("meeting"), meeting);
    const auto result = ValidateObject(object);
    Require(result.error &&
                result.error->code == document::ValidationErrorCode::kInvalidMeetingMetadata,
            "an unknown meeting state should be rejected");
  }
  {
    auto object = MakeValidMeetingJson();
    auto meeting = object.value(QStringLiteral("meeting")).toObject();
    meeting.insert(QStringLiteral("ended_at"), QStringLiteral("2026-12-18T10:05:00.000Z"));
    object.insert(QStringLiteral("meeting"), meeting);
    const auto result = ValidateObject(object);
    Require(result.error &&
                result.error->code == document::ValidationErrorCode::kInvalidMeetingMetadata,
            "a recording meeting with an end time should be rejected");
  }
  {
    auto object = MakeValidMeetingJson();
    auto meeting = object.value(QStringLiteral("meeting")).toObject();
    meeting.insert(QStringLiteral("state"), QStringLiteral("completed"));
    object.insert(QStringLiteral("meeting"), meeting);
    const auto result = ValidateObject(object);
    Require(result.error &&
                result.error->code == document::ValidationErrorCode::kInvalidMeetingMetadata,
            "a completed meeting without an end time should be rejected");
  }
  {
    auto object = MakeValidMeetingJson();
    object.remove(QStringLiteral("transcript"));
    const auto result = ValidateObject(object);
    Require(result.error &&
                result.error->code == document::ValidationErrorCode::kInvalidTranscriptPhrase,
            "a meeting without a transcript should be rejected");
  }
  {
    auto object = MakeValidMeetingJson();
    auto transcript = object.value(QStringLiteral("transcript")).toObject();
    transcript.insert(QStringLiteral("phrases"), QJsonValue::Undefined);
    object.insert(QStringLiteral("transcript"), transcript);
    const auto result = ValidateObject(object);
    Require(result.error &&
                result.error->code == document::ValidationErrorCode::kInvalidTranscriptPhrase,
            "a transcript whose phrases are not an array should be rejected");
  }
  {
    auto object = MakeValidMeetingJson();
    auto transcript = object.value(QStringLiteral("transcript")).toObject();
    auto phrases = transcript.value(QStringLiteral("phrases")).toArray();
    auto phrase = phrases.at(0).toObject();
    phrase.remove(QStringLiteral("evidence_id"));
    phrases.replace(0, phrase);
    transcript.insert(QStringLiteral("phrases"), phrases);
    object.insert(QStringLiteral("transcript"), transcript);
    const auto result = ValidateObject(object);
    Require(result.error &&
                result.error->code == document::ValidationErrorCode::kInvalidTranscriptPhrase,
            "a phrase without an evidence id should be rejected");
  }
  {
    auto object = MakeValidMeetingJson();
    auto transcript = object.value(QStringLiteral("transcript")).toObject();
    auto phrases = transcript.value(QStringLiteral("phrases")).toArray();
    auto phrase = phrases.at(1).toObject();
    phrase.insert(QStringLiteral("evidence_id"), QStringLiteral("e-1"));
    phrases.replace(1, phrase);
    transcript.insert(QStringLiteral("phrases"), phrases);
    object.insert(QStringLiteral("transcript"), transcript);
    const auto result = ValidateObject(object);
    Require(result.error &&
                result.error->code == document::ValidationErrorCode::kInvalidTranscriptPhrase,
            "duplicate evidence ids should be rejected");
  }
  {
    auto object = MakeValidMeetingJson();
    auto transcript = object.value(QStringLiteral("transcript")).toObject();
    auto phrases = transcript.value(QStringLiteral("phrases")).toArray();
    auto phrase = phrases.at(0).toObject();
    phrase.insert(QStringLiteral("role"), QStringLiteral("speaker"));
    phrases.replace(0, phrase);
    transcript.insert(QStringLiteral("phrases"), phrases);
    object.insert(QStringLiteral("transcript"), transcript);
    const auto result = ValidateObject(object);
    Require(result.error &&
                result.error->code == document::ValidationErrorCode::kInvalidTranscriptPhrase,
            "an unknown phrase role should be rejected");
  }
  {
    auto object = MakeValidMeetingJson();
    auto transcript = object.value(QStringLiteral("transcript")).toObject();
    auto phrases = transcript.value(QStringLiteral("phrases")).toArray();
    auto phrase = phrases.at(0).toObject();
    phrase.insert(QStringLiteral("end_ms"), 500);
    phrases.replace(0, phrase);
    transcript.insert(QStringLiteral("phrases"), phrases);
    object.insert(QStringLiteral("transcript"), transcript);
    const auto result = ValidateObject(object);
    Require(result.error &&
                result.error->code == document::ValidationErrorCode::kInvalidTranscriptPhrase,
            "a phrase ending before it starts should be rejected");
  }
  {
    auto object = MakeValidMeetingJson();
    auto transcript = object.value(QStringLiteral("transcript")).toObject();
    const auto phrases = transcript.value(QStringLiteral("phrases")).toArray();
    QJsonArray reversed;
    for (qsizetype index = phrases.size() - 1; index >= 0; --index) {
      reversed.append(phrases.at(index));
    }
    transcript.insert(QStringLiteral("phrases"), reversed);
    object.insert(QStringLiteral("transcript"), transcript);
    const auto result = ValidateObject(object);
    Require(result.error &&
                result.error->code == document::ValidationErrorCode::kInvalidTranscriptPhrase,
            "out-of-order phrases should be rejected");
  }
}

auto MakeValidSummary() -> QJsonObject {
  const QJsonObject overview{
      {QStringLiteral("text"), QStringLiteral("The team agreed on the plan.")},
      {QStringLiteral("evidence_ids"), QJsonArray{QStringLiteral("e-1")}},
  };
  const QJsonObject point{
      {QStringLiteral("text"), QStringLiteral("Ship the report")},
      {QStringLiteral("evidence_ids"), QJsonArray{QStringLiteral("e-2")}},
  };
  const QJsonObject task{
      {QStringLiteral("text"), QStringLiteral("Send the report")},
      {QStringLiteral("evidence_ids"), QJsonArray{QStringLiteral("e-1")}},
      {QStringLiteral("meeting"), false},
      {QStringLiteral("date"), QStringLiteral("2026-12-19")},
      {QStringLiteral("time"), QStringLiteral("10:00")},
  };
  const QJsonObject question{
      {QStringLiteral("text"), QStringLiteral("Who reviews the report?")},
      {QStringLiteral("evidence_ids"), QJsonArray{QStringLiteral("e-2")}},
  };
  return QJsonObject{
      {QStringLiteral("format"), 2},
      {QStringLiteral("overview"), overview},
      {QStringLiteral("key_points"), QJsonArray{point}},
      {QStringLiteral("tasks"), QJsonArray{task}},
      {QStringLiteral("open_questions"), QJsonArray{question}},
  };
}

void TestSummaryRoundTripAndCitationValidation() {
  auto meeting = MakeValidMeeting();
  meeting.state = document::MeetingLifecycleState::kCompleted;
  meeting.ended_at = "2026-12-18T10:05:00.000Z";
  meeting.summary = MakeValidSummary();
  const auto json = document::SerializeMeetingDocument(meeting);
  const auto validation = document::ValidateMeetingSnapshotJson(json);
  Require(!validation.error, "a summary with resolvable citations should validate");

  document::MeetingDocument parsed;
  std::string error;
  Require(document::ParseMeetingDocument(
              std::string_view(json.constData(), static_cast<std::size_t>(json.size())), &parsed,
              &error),
          "a meeting with a summary should parse: " + error);
  Require(parsed.summary.has_value(), "the summary should round-trip");
  Require(parsed.summary->value(QStringLiteral("overview"))
                  .toObject()
                  .value(QStringLiteral("text"))
                  .toString() == "The team agreed on the plan.",
          "the summary overview should round-trip");
  Require(document::MeetingPlainTextFromSnapshot(json).find("Summary: The team agreed") !=
              std::string::npos,
          "plain text should include the summary");

  auto bad = MakeValidSummary();
  auto overview = bad.value(QStringLiteral("overview")).toObject();
  overview.insert(QStringLiteral("evidence_ids"), QJsonArray{QStringLiteral("missing")});
  bad.insert(QStringLiteral("overview"), overview);
  Require(!document::ValidateMeetingSummary(parsed, bad, &error) &&
              error.find("not in its transcript") != std::string::npos,
          "a summary citation that does not resolve to a stored phrase should be rejected");

  auto empty_with_citations = MakeValidSummary();
  auto empty_overview = empty_with_citations.value(QStringLiteral("overview")).toObject();
  empty_overview.insert(QStringLiteral("text"), QString());
  empty_overview.insert(QStringLiteral("evidence_ids"), QJsonArray{QStringLiteral("e-1")});
  empty_with_citations.insert(QStringLiteral("overview"), empty_overview);
  Require(!document::ValidateMeetingSummary(parsed, empty_with_citations, &error),
          "an empty overview must not carry citations");

  auto object = QJsonDocument::fromJson(json).object();
  object.insert(QStringLiteral("summary"), MakeValidSummary());
  auto meeting_object = object.value(QStringLiteral("meeting")).toObject();
  meeting_object.insert(QStringLiteral("state"), QStringLiteral("recording"));
  meeting_object.remove(QStringLiteral("ended_at"));
  object.insert(QStringLiteral("meeting"), meeting_object);
  const auto recording_result = ValidateObject(object);
  Require(recording_result.error &&
              recording_result.error->code == document::ValidationErrorCode::kInvalidSummary,
          "a recording meeting should not carry a summary");
}

void TestMeetingKindIsRegisteredInTheDefaultRegistry() {
  const auto& registry = document::DocumentKindRegistry::Default();
  const auto* descriptor = registry.Find(document::DocumentKind::kMeeting);
  Require(descriptor != nullptr, "the meeting kind should be in the default registry");
  const auto snapshot = document::SerializeMeetingDocument(MakeValidMeeting());
  Require(!descriptor->validator(snapshot).error,
          "the registered meeting validator should accept a meeting snapshot");
  Require(descriptor->plain_text != nullptr &&
              descriptor->plain_text(snapshot).find("first") != std::string::npos,
          "the registered plain-text extractor should read the transcript");
}

}  // namespace

int main() {
  TestRoundTripPreservesPhrasesAndEvidenceIds();
  TestEmptyMeetingSnapshotIsValid();
  TestValidatorRejectsMalformedMeetingAndTranscript();
  TestSummaryRoundTripAndCitationValidation();
  TestMeetingKindIsRegisteredInTheDefaultRegistry();
  std::cout << "meeting document tests passed\n";
  return EXIT_SUCCESS;
}
