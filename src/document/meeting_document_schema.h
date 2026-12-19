#ifndef CPPWIKI_SRC_DOCUMENT_MEETING_DOCUMENT_SCHEMA_H_
#define CPPWIKI_SRC_DOCUMENT_MEETING_DOCUMENT_SCHEMA_H_

#include <QByteArray>
#include <QJsonObject>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "document/document_kind.h"
#include "document/document_validator.h"

namespace cppwiki::document {

// Typed property names carried by every meeting record (see the kind descriptor).
inline constexpr std::string_view kMeetingParticipantsProperty = "Participants";
inline constexpr std::string_view kMeetingStartTimeProperty = "Start time";
inline constexpr std::string_view kMeetingEndTimeProperty = "End time";
inline constexpr std::string_view kMeetingStateProperty = "State";
inline constexpr std::string_view kMeetingSourceCallProperty = "Source call";

enum class MeetingLifecycleState { kRecording, kCompleted, kFailed };

[[nodiscard]] auto ToString(MeetingLifecycleState state) -> std::string_view;
[[nodiscard]] auto MeetingLifecycleStateFromString(std::string_view value)
    -> std::optional<MeetingLifecycleState>;

enum class MeetingTrackRole { kHost, kParticipant };

[[nodiscard]] auto ToString(MeetingTrackRole role) -> std::string_view;
[[nodiscard]] auto MeetingTrackRoleFromString(std::string_view value)
    -> std::optional<MeetingTrackRole>;

// One persisted transcript phrase. `evidence_id` is assigned when the phrase is produced and is
// never regenerated from its position, so citations stay stable across reloads and sync.
struct MeetingTranscriptPhrase {
  std::string evidence_id;
  std::string track_id;
  MeetingTrackRole role{MeetingTrackRole::kParticipant};
  std::string speaker_name;
  std::int64_t start_ms = 0;
  std::int64_t end_ms = 0;
  std::string text;
};

// The structured content of a meeting record document. The record itself is a normal synced
// document; this object is serialized into its raw snapshot.
struct MeetingDocument {
  std::string title;
  std::string call_id;
  MeetingLifecycleState state{MeetingLifecycleState::kRecording};
  std::string started_at;
  std::optional<std::string> ended_at;
  std::optional<std::string> error;
  std::vector<MeetingTranscriptPhrase> phrases;
  // Format-2 summary produced by the summary pipeline. Absent until a summary run succeeds.
  std::optional<QJsonObject> summary;
};

// Sorts phrases into the canonical transcript order: start time, end time, track, evidence id.
void SortMeetingPhrases(std::vector<MeetingTranscriptPhrase>* phrases);

[[nodiscard]] auto SerializeMeetingDocument(const MeetingDocument& document) -> QByteArray;

// Parses a meeting snapshot and fills `error` on failure. Validates the same shape as
// ValidateMeetingSnapshotJson().
[[nodiscard]] auto ParseMeetingDocument(std::string_view snapshot_json, MeetingDocument* document,
                                        std::string* error) -> bool;

// Validates a format-2 summary against the meeting's transcript: shape and limits, unique
// evidence ids, and every cited id must resolve to a stored phrase.
[[nodiscard]] auto ValidateMeetingSummary(const MeetingDocument& document,
                                          const QJsonObject& summary, std::string* error) -> bool;

// Seed content of a new meeting record: no phrases and no participants yet.
[[nodiscard]] auto MakeEmptyMeetingSnapshot(std::string_view document_id, std::string_view title)
    -> QByteArray;

// DocumentKindValidator for meeting records: validates the meeting metadata and every transcript
// phrase, including ordering and unique evidence ids.
[[nodiscard]] auto ValidateMeetingSnapshotJson(const QByteArray& snapshot_json)
    -> DocumentValidator::Result;

// Plain text for search/LLM consumption: title, metadata, participants and phrase text in
// transcript order.
[[nodiscard]] auto MeetingPlainTextFromSnapshot(const QByteArray& snapshot_json) -> std::string;

[[nodiscard]] auto FindMeetingPhraseByEvidenceId(const MeetingDocument& document,
                                                 std::string_view evidence_id)
    -> const MeetingTranscriptPhrase*;

// Distinct, non-blank speaker names in first-seen transcript order.
[[nodiscard]] auto MeetingParticipantNames(const MeetingDocument& document)
    -> std::vector<std::string>;

}  // namespace cppwiki::document

#endif  // CPPWIKI_SRC_DOCUMENT_MEETING_DOCUMENT_SCHEMA_H_
