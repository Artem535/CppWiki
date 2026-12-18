#include "document/meeting_document_schema.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QRegularExpression>
#include <QString>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace cppwiki::document {
namespace {

struct MeetingParseError {
  ValidationErrorCode code;
  std::string message;
};

struct MeetingParseOutcome {
  std::optional<MeetingDocument> document;
  std::optional<MeetingParseError> error;
};

auto MakeParseError(ValidationErrorCode code, std::string message) -> MeetingParseOutcome {
  return MeetingParseOutcome{
      .document = std::nullopt,
      .error = MeetingParseError{.code = code, .message = std::move(message)},
  };
}

auto ReadString(const QJsonValue& value, std::string* out) -> bool {
  if (!value.isString()) {
    return false;
  }
  *out = value.toString().toStdString();
  return true;
}

auto ReadNonEmptyString(const QJsonValue& value, std::string* out) -> bool {
  if (!ReadString(value, out)) {
    return false;
  }
  return !out->empty();
}

auto ReadInt64(const QJsonValue& value, std::int64_t* out) -> bool {
  if (!value.isDouble()) {
    return false;
  }
  const double raw = value.toDouble();
  if (!std::isfinite(raw)) {
    return false;
  }
  const qint64 integer = value.toInteger();
  if (static_cast<double>(integer) != raw) {
    return false;
  }
  *out = static_cast<std::int64_t>(integer);
  return true;
}

auto PhraseOrderLess(const MeetingTranscriptPhrase& lhs, const MeetingTranscriptPhrase& rhs)
    -> bool {
  return std::tie(lhs.start_ms, lhs.end_ms, lhs.track_id, lhs.evidence_id) <
         std::tie(rhs.start_ms, rhs.end_ms, rhs.track_id, rhs.evidence_id);
}

auto ParsePhrase(const QJsonValue& value, MeetingTranscriptPhrase* phrase, std::string* error)
    -> bool {
  if (!value.isObject()) {
    *error = "Each transcript phrase must be an object.";
    return false;
  }
  const auto object = value.toObject();
  if (!ReadNonEmptyString(object.value(QStringLiteral("evidence_id")), &phrase->evidence_id)) {
    *error = "A transcript phrase must have a non-empty evidence_id string.";
    return false;
  }
  if (!ReadNonEmptyString(object.value(QStringLiteral("track_id")), &phrase->track_id)) {
    *error = "A transcript phrase must have a non-empty track_id string.";
    return false;
  }
  std::string role;
  if (!ReadString(object.value(QStringLiteral("role")), &role)) {
    *error = "A transcript phrase must have a role string.";
    return false;
  }
  const auto parsed_role = MeetingTrackRoleFromString(role);
  if (!parsed_role) {
    *error = "A transcript phrase role must be 'host' or 'participant'.";
    return false;
  }
  phrase->role = *parsed_role;
  if (!ReadNonEmptyString(object.value(QStringLiteral("speaker_name")), &phrase->speaker_name)) {
    *error = "A transcript phrase must have a non-empty speaker_name string.";
    return false;
  }
  if (!ReadInt64(object.value(QStringLiteral("start_ms")), &phrase->start_ms) ||
      !ReadInt64(object.value(QStringLiteral("end_ms")), &phrase->end_ms)) {
    *error = "A transcript phrase must have integer start_ms and end_ms values.";
    return false;
  }
  if (phrase->start_ms < 0 || phrase->end_ms < phrase->start_ms) {
    *error = "A transcript phrase must have non-negative times with end_ms >= start_ms.";
    return false;
  }
  if (!ReadString(object.value(QStringLiteral("text")), &phrase->text)) {
    *error = "A transcript phrase must have a text string.";
    return false;
  }
  return true;
}

auto CheckEvidenceIds(const QJsonValue& value, const std::set<std::string>& allowed,
                      bool allow_empty, const std::string& where, std::string* error) -> bool {
  if (!value.isArray()) {
    *error = where + " must have an evidence_ids array.";
    return false;
  }
  const auto ids = value.toArray();
  if (ids.isEmpty()) {
    if (!allow_empty) {
      *error = where + " must cite at least one evidence id.";
      return false;
    }
    return true;
  }
  if (ids.size() > 8) {
    *error = where + " may cite at most eight evidence ids.";
    return false;
  }
  std::set<std::string> seen;
  for (const auto& id : ids) {
    if (!id.isString()) {
      *error = where + " evidence ids must be strings.";
      return false;
    }
    const auto text = id.toString().toStdString();
    if (!seen.insert(text).second) {
      *error = where + " evidence ids must be unique.";
      return false;
    }
    if (!allowed.contains(text)) {
      *error = where + " cites an evidence id that is not in its transcript: " + text;
      return false;
    }
  }
  return true;
}

auto CheckSummaryTextItem(const QJsonValue& value, int max_length, bool allow_empty,
                          const std::set<std::string>& allowed, const std::string& where,
                          std::string* error) -> bool {
  if (!value.isObject()) {
    *error = where + " must be an object.";
    return false;
  }
  const auto object = value.toObject();
  if (!object.value(QStringLiteral("text")).isString()) {
    *error = where + " must have a text string.";
    return false;
  }
  const auto text = object.value(QStringLiteral("text")).toString();
  if (text.size() > max_length) {
    *error = where + " text is too long.";
    return false;
  }
  if (text.trimmed().isEmpty()) {
    if (!allow_empty) {
      *error = where + " text must not be empty.";
      return false;
    }
    const auto ids = object.value(QStringLiteral("evidence_ids"));
    if (!ids.isArray() || !ids.toArray().isEmpty()) {
      *error = where + " must have empty evidence_ids when its text is empty.";
      return false;
    }
    return true;
  }
  return CheckEvidenceIds(object.value(QStringLiteral("evidence_ids")), allowed, false, where,
                          error);
}

auto CheckTaskItem(const QJsonValue& value, const std::set<std::string>& allowed,
                   const std::string& where, std::string* error) -> bool {
  if (!CheckSummaryTextItem(value, 160, false, allowed, where, error)) {
    return false;
  }
  const auto object = value.toObject();
  if (!object.value(QStringLiteral("meeting")).isBool()) {
    *error = where + " must have a boolean meeting field.";
    return false;
  }
  if (!object.value(QStringLiteral("date")).isString() ||
      !object.value(QStringLiteral("time")).isString()) {
    *error = where + " must have date and time strings.";
    return false;
  }
  const auto date = object.value(QStringLiteral("date")).toString();
  const auto time = object.value(QStringLiteral("time")).toString();
  static const QRegularExpression date_pattern(QStringLiteral(R"(^\d{4}-\d{2}-\d{2}$)"));
  static const QRegularExpression time_pattern(
      QStringLiteral(R"(^([01][0-9]|2[0-3]):[0-5][0-9]$)"));
  if (!date.isEmpty() && !date_pattern.match(date).hasMatch()) {
    *error = where + " has an invalid date.";
    return false;
  }
  if (!time.isEmpty() && !time_pattern.match(time).hasMatch()) {
    *error = where + " has an invalid time.";
    return false;
  }
  return true;
}

auto ValidateSummaryObject(const QJsonObject& summary, const std::set<std::string>& allowed,
                           std::string* error) -> bool {
  const auto format = summary.value(QStringLiteral("format"));
  if (!format.isDouble() || format.toInteger() != 2) {
    *error = "A meeting summary must have format 2.";
    return false;
  }
  if (!CheckSummaryTextItem(summary.value(QStringLiteral("overview")), 1000, true, allowed,
                            "The summary overview", error)) {
    return false;
  }
  const auto points = summary.value(QStringLiteral("key_points"));
  if (!points.isArray() || points.toArray().size() > 10) {
    *error = "A meeting summary may have at most ten key points.";
    return false;
  }
  for (const auto& point : points.toArray()) {
    if (!CheckSummaryTextItem(point, 120, false, allowed, "A key point", error)) {
      return false;
    }
  }
  const auto tasks = summary.value(QStringLiteral("tasks"));
  if (!tasks.isArray() || tasks.toArray().size() > 8) {
    *error = "A meeting summary may have at most eight tasks.";
    return false;
  }
  for (const auto& task : tasks.toArray()) {
    if (!CheckTaskItem(task, allowed, "A summary task", error)) {
      return false;
    }
  }
  const auto questions = summary.value(QStringLiteral("open_questions"));
  if (!questions.isArray() || questions.toArray().size() > 5) {
    *error = "A meeting summary may have at most five open questions.";
    return false;
  }
  for (const auto& question : questions.toArray()) {
    if (!CheckSummaryTextItem(question, 160, false, allowed, "An open question", error)) {
      return false;
    }
  }
  return true;
}

auto ParseMeetingDocumentImpl(const QByteArray& snapshot_json) -> MeetingParseOutcome {
  const auto parsed = QJsonDocument::fromJson(snapshot_json);
  if (parsed.isNull() && !snapshot_json.trimmed().isEmpty()) {
    return MakeParseError(ValidationErrorCode::kInvalidJson, "Snapshot payload is not valid JSON.");
  }
  if (!parsed.isObject()) {
    return MakeParseError(ValidationErrorCode::kInvalidRoot,
                          "A meeting record snapshot must be a JSON object.");
  }
  const auto root = parsed.object();

  const auto schema_version = root.value(QStringLiteral("schema_version"));
  std::int64_t version = 0;
  if (!ReadInt64(schema_version, &version)) {
    return MakeParseError(ValidationErrorCode::kMissingSchemaVersion,
                          "A meeting record must have a numeric schema_version.");
  }
  if (version != 1) {
    return MakeParseError(ValidationErrorCode::kUnsupportedSchemaVersion,
                          "This meeting record uses an unsupported schema_version.");
  }

  MeetingDocument document;
  if (!ReadNonEmptyString(root.value(QStringLiteral("title")), &document.title)) {
    return MakeParseError(ValidationErrorCode::kInvalidMeetingMetadata,
                          "A meeting record must have a non-empty title string.");
  }

  const auto meeting_value = root.value(QStringLiteral("meeting"));
  if (!meeting_value.isObject()) {
    return MakeParseError(ValidationErrorCode::kInvalidMeetingMetadata,
                          "A meeting record must have a meeting object.");
  }
  const auto meeting = meeting_value.toObject();
  if (!ReadNonEmptyString(meeting.value(QStringLiteral("call_id")), &document.call_id)) {
    return MakeParseError(ValidationErrorCode::kInvalidMeetingMetadata,
                          "Meeting metadata must have a non-empty call_id string.");
  }
  std::string state_text;
  if (!ReadString(meeting.value(QStringLiteral("state")), &state_text)) {
    return MakeParseError(ValidationErrorCode::kInvalidMeetingMetadata,
                          "Meeting metadata must have a state string.");
  }
  const auto state = MeetingLifecycleStateFromString(state_text);
  if (!state) {
    return MakeParseError(ValidationErrorCode::kInvalidMeetingMetadata,
                          "Meeting state must be 'recording', 'completed' or 'failed'.");
  }
  document.state = *state;
  if (!ReadNonEmptyString(meeting.value(QStringLiteral("started_at")), &document.started_at)) {
    return MakeParseError(ValidationErrorCode::kInvalidMeetingMetadata,
                          "Meeting metadata must have a non-empty started_at string.");
  }
  const auto ended_at = meeting.value(QStringLiteral("ended_at"));
  if (!ended_at.isUndefined() && !ended_at.isNull()) {
    std::string ended;
    if (!ReadNonEmptyString(ended_at, &ended)) {
      return MakeParseError(ValidationErrorCode::kInvalidMeetingMetadata,
                            "Meeting ended_at must be a non-empty string when present.");
    }
    document.ended_at = std::move(ended);
  }
  if (document.state == MeetingLifecycleState::kRecording && document.ended_at) {
    return MakeParseError(ValidationErrorCode::kInvalidMeetingMetadata,
                          "A recording meeting must not have an ended_at value.");
  }
  if (document.state != MeetingLifecycleState::kRecording && !document.ended_at) {
    return MakeParseError(ValidationErrorCode::kInvalidMeetingMetadata,
                          "A completed or failed meeting must have an ended_at value.");
  }
  const auto error_value = meeting.value(QStringLiteral("error"));
  if (!error_value.isUndefined() && !error_value.isNull()) {
    std::string error_text;
    if (!ReadString(error_value, &error_text)) {
      return MakeParseError(ValidationErrorCode::kInvalidMeetingMetadata,
                            "Meeting error must be a string when present.");
    }
    if (!error_text.empty()) {
      document.error = std::move(error_text);
    }
  }

  const auto transcript_value = root.value(QStringLiteral("transcript"));
  if (!transcript_value.isObject()) {
    return MakeParseError(ValidationErrorCode::kInvalidTranscriptPhrase,
                          "A meeting record must have a transcript object.");
  }
  const auto transcript = transcript_value.toObject();
  const auto phrases_value = transcript.value(QStringLiteral("phrases"));
  if (!phrases_value.isArray()) {
    return MakeParseError(ValidationErrorCode::kInvalidTranscriptPhrase,
                          "Meeting transcript phrases must be an array.");
  }
  const auto phrases = phrases_value.toArray();
  document.phrases.reserve(static_cast<std::size_t>(phrases.size()));
  std::set<std::string> evidence_ids;
  for (const auto& phrase_value : phrases) {
    MeetingTranscriptPhrase phrase;
    std::string phrase_error;
    if (!ParsePhrase(phrase_value, &phrase, &phrase_error)) {
      return MakeParseError(ValidationErrorCode::kInvalidTranscriptPhrase, std::move(phrase_error));
    }
    if (!evidence_ids.insert(phrase.evidence_id).second) {
      return MakeParseError(ValidationErrorCode::kInvalidTranscriptPhrase,
                            "Transcript evidence ids must be unique within a meeting.");
    }
    if (!document.phrases.empty() && PhraseOrderLess(phrase, document.phrases.back())) {
      return MakeParseError(
          ValidationErrorCode::kInvalidTranscriptPhrase,
          "Transcript phrases must be ordered by start_ms, end_ms, track_id and evidence_id.");
    }
    document.phrases.push_back(std::move(phrase));
  }

  const auto summary_value = root.value(QStringLiteral("summary"));
  if (!summary_value.isUndefined() && !summary_value.isNull()) {
    if (!summary_value.isObject()) {
      return MakeParseError(ValidationErrorCode::kInvalidSummary,
                            "A meeting record summary must be an object.");
    }
    std::string summary_error;
    if (!ValidateSummaryObject(summary_value.toObject(), evidence_ids, &summary_error)) {
      return MakeParseError(ValidationErrorCode::kInvalidSummary, std::move(summary_error));
    }
    if (document.state != MeetingLifecycleState::kCompleted) {
      return MakeParseError(ValidationErrorCode::kInvalidSummary,
                            "A meeting summary requires a completed meeting.");
    }
    document.summary = summary_value.toObject();
  }

  return MeetingParseOutcome{.document = std::move(document), .error = std::nullopt};
}

auto JsonString(const std::string& value) -> QJsonValue {
  return QJsonValue(QString::fromStdString(value));
}

}  // namespace

auto ToString(MeetingLifecycleState state) -> std::string_view {
  switch (state) {
    case MeetingLifecycleState::kRecording:
      return "recording";
    case MeetingLifecycleState::kCompleted:
      return "completed";
    case MeetingLifecycleState::kFailed:
      return "failed";
  }
  return "unknown";
}

auto MeetingLifecycleStateFromString(std::string_view value)
    -> std::optional<MeetingLifecycleState> {
  if (value == "recording") {
    return MeetingLifecycleState::kRecording;
  }
  if (value == "completed") {
    return MeetingLifecycleState::kCompleted;
  }
  if (value == "failed") {
    return MeetingLifecycleState::kFailed;
  }
  return std::nullopt;
}

auto ToString(MeetingTrackRole role) -> std::string_view {
  switch (role) {
    case MeetingTrackRole::kHost:
      return "host";
    case MeetingTrackRole::kParticipant:
      return "participant";
  }
  return "participant";
}

auto MeetingTrackRoleFromString(std::string_view value) -> std::optional<MeetingTrackRole> {
  if (value == "host") {
    return MeetingTrackRole::kHost;
  }
  if (value == "participant") {
    return MeetingTrackRole::kParticipant;
  }
  return std::nullopt;
}

void SortMeetingPhrases(std::vector<MeetingTranscriptPhrase>* phrases) {
  if (phrases == nullptr) {
    return;
  }
  std::sort(phrases->begin(), phrases->end(), PhraseOrderLess);
}

auto SerializeMeetingDocument(const MeetingDocument& document) -> QByteArray {
  QJsonObject meeting;
  meeting.insert(QStringLiteral("call_id"), JsonString(document.call_id));
  meeting.insert(QStringLiteral("state"), JsonString(std::string(ToString(document.state))));
  meeting.insert(QStringLiteral("started_at"), JsonString(document.started_at));
  if (document.ended_at) {
    meeting.insert(QStringLiteral("ended_at"), JsonString(*document.ended_at));
  }
  if (document.error) {
    meeting.insert(QStringLiteral("error"), JsonString(*document.error));
  }

  QJsonArray phrases;
  for (const auto& phrase : document.phrases) {
    QJsonObject object;
    object.insert(QStringLiteral("evidence_id"), JsonString(phrase.evidence_id));
    object.insert(QStringLiteral("track_id"), JsonString(phrase.track_id));
    object.insert(QStringLiteral("role"), JsonString(std::string(ToString(phrase.role))));
    object.insert(QStringLiteral("speaker_name"), JsonString(phrase.speaker_name));
    object.insert(QStringLiteral("start_ms"), static_cast<qint64>(phrase.start_ms));
    object.insert(QStringLiteral("end_ms"), static_cast<qint64>(phrase.end_ms));
    object.insert(QStringLiteral("text"), JsonString(phrase.text));
    phrases.append(object);
  }
  QJsonObject transcript;
  transcript.insert(QStringLiteral("phrases"), phrases);

  QJsonObject root;
  root.insert(QStringLiteral("schema_version"), 1);
  root.insert(QStringLiteral("title"), JsonString(document.title));
  root.insert(QStringLiteral("meeting"), meeting);
  root.insert(QStringLiteral("transcript"), transcript);
  if (document.summary) {
    root.insert(QStringLiteral("summary"), *document.summary);
  }
  return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

auto ParseMeetingDocument(std::string_view snapshot_json, MeetingDocument* document,
                          std::string* error) -> bool {
  const QByteArray bytes(snapshot_json.data(), static_cast<qsizetype>(snapshot_json.size()));
  auto outcome = ParseMeetingDocumentImpl(bytes);
  if (!outcome.document) {
    if (error != nullptr) {
      *error = outcome.error ? outcome.error->message : "Invalid meeting record.";
    }
    return false;
  }
  if (document != nullptr) {
    *document = std::move(*outcome.document);
  }
  return true;
}

auto ValidateMeetingSummary(const MeetingDocument& document, const QJsonObject& summary,
                            std::string* error) -> bool {
  std::set<std::string> evidence_ids;
  for (const auto& phrase : document.phrases) {
    evidence_ids.insert(phrase.evidence_id);
  }
  return ValidateSummaryObject(summary, evidence_ids, error);
}

auto MakeEmptyMeetingSnapshot(std::string_view document_id, std::string_view title) -> QByteArray {
  MeetingDocument document;
  document.title = title.empty() ? std::string("Meeting") : std::string(title);
  document.call_id = document_id.empty() ? std::string("meeting") : std::string(document_id);
  document.state = MeetingLifecycleState::kRecording;
  document.started_at = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString();
  return SerializeMeetingDocument(document);
}

auto ValidateMeetingSnapshotJson(const QByteArray& snapshot_json) -> DocumentValidator::Result {
  auto outcome = ParseMeetingDocumentImpl(snapshot_json);
  if (!outcome.document) {
    const auto code = outcome.error ? outcome.error->code : ValidationErrorCode::kInvalidJson;
    const auto message =
        outcome.error ? outcome.error->message : "Invalid meeting record snapshot.";
    return DocumentValidator::Result{
        .document = std::nullopt,
        .snapshot = std::nullopt,
        .raw_snapshot_json = {},
        .error = ValidationError{.code = code, .message = message},
    };
  }
  return DocumentValidator::Result{
      .document = std::nullopt,
      .snapshot = std::nullopt,
      .raw_snapshot_json =
          std::string(snapshot_json.constData(), static_cast<std::size_t>(snapshot_json.size())),
      .error = std::nullopt,
  };
}

auto MeetingParticipantNames(const MeetingDocument& document) -> std::vector<std::string> {
  std::vector<std::string> names;
  for (const auto& phrase : document.phrases) {
    if (phrase.speaker_name.empty()) {
      continue;
    }
    if (std::find(names.begin(), names.end(), phrase.speaker_name) == names.end()) {
      names.push_back(phrase.speaker_name);
    }
  }
  return names;
}

auto FindMeetingPhraseByEvidenceId(const MeetingDocument& document, std::string_view evidence_id)
    -> const MeetingTranscriptPhrase* {
  const auto found = std::find_if(document.phrases.begin(), document.phrases.end(),
                                  [evidence_id](const MeetingTranscriptPhrase& phrase) {
                                    return std::string_view(phrase.evidence_id) == evidence_id;
                                  });
  return found == document.phrases.end() ? nullptr : &*found;
}

auto MeetingPlainTextFromSnapshot(const QByteArray& snapshot_json) -> std::string {
  MeetingDocument document;
  if (!ParseMeetingDocument(std::string_view(snapshot_json.constData(),
                                             static_cast<std::size_t>(snapshot_json.size())),
                            &document, nullptr)) {
    return {};
  }

  std::ostringstream out;
  out << document.title << '\n';
  out << "Call: " << document.call_id << '\n';
  out << "State: " << ToString(document.state) << '\n';
  out << "Started: " << document.started_at << '\n';
  if (document.ended_at) {
    out << "Ended: " << *document.ended_at << '\n';
  }
  const auto participants = MeetingParticipantNames(document);
  if (!participants.empty()) {
    out << "Participants: ";
    for (std::size_t index = 0; index < participants.size(); ++index) {
      if (index != 0) {
        out << ", ";
      }
      out << participants[index];
    }
    out << '\n';
  }
  for (const auto& phrase : document.phrases) {
    out << '[' << phrase.start_ms << '-' << phrase.end_ms << " ms] " << phrase.speaker_name << ": "
        << phrase.text << '\n';
  }
  if (document.summary) {
    const auto summary = *document.summary;
    const auto item_text = [](const QJsonValue& value) {
      return value.toObject().value(QStringLiteral("text")).toString().toStdString();
    };
    const auto overview = item_text(summary.value(QStringLiteral("overview")));
    if (!overview.empty()) {
      out << "Summary: " << overview << '\n';
    }
    for (const auto& point : summary.value(QStringLiteral("key_points")).toArray()) {
      const auto text = item_text(point);
      if (!text.empty()) {
        out << "Key point: " << text << '\n';
      }
    }
    for (const auto& task : summary.value(QStringLiteral("tasks")).toArray()) {
      const auto text = item_text(task);
      if (!text.empty()) {
        out << "Task: " << text << '\n';
      }
    }
    for (const auto& question : summary.value(QStringLiteral("open_questions")).toArray()) {
      const auto text = item_text(question);
      if (!text.empty()) {
        out << "Open question: " << text << '\n';
      }
    }
  }
  return out.str();
}

}  // namespace cppwiki::document
