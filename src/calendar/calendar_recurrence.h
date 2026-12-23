#ifndef CPPWIKI_SRC_CALENDAR_CALENDAR_RECURRENCE_H_
#define CPPWIKI_SRC_CALENDAR_CALENDAR_RECURRENCE_H_

#include <QDateTime>
#include <string>
#include <string_view>
#include <vector>

#include "document/calendar_entities_schema.h"

namespace cppwiki::calendar {

// One expanded occurrence of a calendar event document. Occurrences are generated in memory;
// the event series remains a single document. `occurrence_start` is the stable key used for
// recurrence exclusions and for series-aware edits/deletes.
struct CalendarOccurrence {
  std::string document_id;
  std::string occurrence_start;
  QDateTime start;
  QDateTime end;
  document::CalendarEventDocument event;
};

[[nodiscard]] auto ParseCalendarDateTime(std::string_view value) -> QDateTime;
[[nodiscard]] auto FormatCalendarDateTime(const QDateTime& value) -> std::string;

// Expands `event` into all occurrences that overlap [range_start, range_end). Only occurrences
// within the requested window are returned; the series itself is not materialized on disk.
[[nodiscard]] auto ExpandOccurrences(const std::string& document_id,
                                     const document::CalendarEventDocument& event,
                                     const QDateTime& range_start, const QDateTime& range_end)
    -> std::vector<CalendarOccurrence>;

// True when `event` has at least one occurrence whose start is strictly before `before`.
// Used by series truncation to decide whether the prefix is empty and the document can be
// trashed instead of leaving an empty series behind.
[[nodiscard]] auto HasOccurrenceBefore(const document::CalendarEventDocument& event,
                                       const QDateTime& before) -> bool;

}  // namespace cppwiki::calendar

#endif  // CPPWIKI_SRC_CALENDAR_CALENDAR_RECURRENCE_H_
