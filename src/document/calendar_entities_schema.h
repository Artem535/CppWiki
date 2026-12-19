#ifndef CPPWIKI_SRC_DOCUMENT_CALENDAR_ENTITIES_SCHEMA_H_
#define CPPWIKI_SRC_DOCUMENT_CALENDAR_ENTITIES_SCHEMA_H_

#include <QByteArray>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "document/document_validator.h"

namespace cppwiki::document {

enum class CalendarEventKind { kWork, kPersonal };
enum class CalendarRecurrenceFrequency { kNone, kDaily, kWeekly, kMonthly, kYearly };
enum class CalendarParticipantType { kClient, kColleague, kGroup };

[[nodiscard]] auto ToString(CalendarEventKind kind) -> std::string_view;
[[nodiscard]] auto ToString(CalendarRecurrenceFrequency frequency) -> std::string_view;
[[nodiscard]] auto ToString(CalendarParticipantType type) -> std::string_view;
[[nodiscard]] auto CalendarEventKindFromString(std::string_view value)
    -> std::optional<CalendarEventKind>;
[[nodiscard]] auto CalendarRecurrenceFrequencyFromString(std::string_view value)
    -> std::optional<CalendarRecurrenceFrequency>;
[[nodiscard]] auto CalendarParticipantTypeFromString(std::string_view value)
    -> std::optional<CalendarParticipantType>;

// Recurrence is stored on the event document. `weekdays` uses ISO numbering (1 = Monday, 7 =
// Sunday) and applies to weekly rules; `until` is an inclusive yyyy-MM-dd date; `exclusions`
// contains the start timestamp (yyyy-MM-ddTHH:mm:ss) of skipped occurrences.
struct CalendarRecurrence {
  CalendarRecurrenceFrequency frequency = CalendarRecurrenceFrequency::kNone;
  int interval = 1;
  std::vector<int> weekdays;
  std::string until;
  std::vector<std::string> exclusions;
};

struct CalendarParticipant {
  CalendarParticipantType type = CalendarParticipantType::kClient;
  std::string id;
};

struct CalendarEventDocument {
  std::string title;
  std::string description;
  CalendarEventKind kind = CalendarEventKind::kWork;
  std::string start;
  std::string end;
  std::string timezone;
  bool all_day = false;
  CalendarRecurrence recurrence;
  std::vector<CalendarParticipant> participants;
};

struct ClientProfileDocument {
  std::string name;
  std::string email;
  std::string phone;
  std::string city;
  std::string country;
  std::string timezone;
  std::string birthday;
  std::string notes;
  bool active = true;
};

struct ColleagueProfileDocument {
  std::string name;
  std::string email;
  std::string phone;
  std::string notes;
};

// A group is a named set of colleagues (see the user decision in issue #283).
struct ColleagueGroupDocument {
  std::string name;
  std::vector<std::string> member_ids;
};

[[nodiscard]] auto SerializeCalendarEventDocument(const CalendarEventDocument& document)
    -> QByteArray;
[[nodiscard]] auto ParseCalendarEventDocument(std::string_view snapshot_json,
                                              CalendarEventDocument* document, std::string* error)
    -> bool;
[[nodiscard]] auto ValidateCalendarEventSnapshotJson(const QByteArray& snapshot_json)
    -> DocumentValidator::Result;
[[nodiscard]] auto MakeEmptyCalendarEventSnapshot(std::string_view document_id,
                                                  std::string_view title) -> QByteArray;
[[nodiscard]] auto CalendarEventPlainTextFromSnapshot(const QByteArray& snapshot_json)
    -> std::string;

[[nodiscard]] auto SerializeClientProfileDocument(const ClientProfileDocument& document)
    -> QByteArray;
[[nodiscard]] auto ParseClientProfileDocument(std::string_view snapshot_json,
                                              ClientProfileDocument* document, std::string* error)
    -> bool;
[[nodiscard]] auto ValidateClientProfileSnapshotJson(const QByteArray& snapshot_json)
    -> DocumentValidator::Result;
[[nodiscard]] auto MakeEmptyClientProfileSnapshot(std::string_view document_id,
                                                  std::string_view title) -> QByteArray;
[[nodiscard]] auto ClientProfilePlainTextFromSnapshot(const QByteArray& snapshot_json)
    -> std::string;

[[nodiscard]] auto SerializeColleagueProfileDocument(const ColleagueProfileDocument& document)
    -> QByteArray;
[[nodiscard]] auto ParseColleagueProfileDocument(std::string_view snapshot_json,
                                                 ColleagueProfileDocument* document,
                                                 std::string* error) -> bool;
[[nodiscard]] auto ValidateColleagueProfileSnapshotJson(const QByteArray& snapshot_json)
    -> DocumentValidator::Result;
[[nodiscard]] auto MakeEmptyColleagueProfileSnapshot(std::string_view document_id,
                                                     std::string_view title) -> QByteArray;
[[nodiscard]] auto ColleagueProfilePlainTextFromSnapshot(const QByteArray& snapshot_json)
    -> std::string;

[[nodiscard]] auto SerializeColleagueGroupDocument(const ColleagueGroupDocument& document)
    -> QByteArray;
[[nodiscard]] auto ParseColleagueGroupDocument(std::string_view snapshot_json,
                                               ColleagueGroupDocument* document, std::string* error)
    -> bool;
[[nodiscard]] auto ValidateColleagueGroupSnapshotJson(const QByteArray& snapshot_json)
    -> DocumentValidator::Result;
[[nodiscard]] auto MakeEmptyColleagueGroupSnapshot(std::string_view document_id,
                                                   std::string_view title) -> QByteArray;
[[nodiscard]] auto ColleagueGroupPlainTextFromSnapshot(const QByteArray& snapshot_json)
    -> std::string;

}  // namespace cppwiki::document

#endif  // CPPWIKI_SRC_DOCUMENT_CALENDAR_ENTITIES_SCHEMA_H_
