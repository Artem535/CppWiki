#include "calendar/calendar_recurrence.h"

#include <QDate>
#include <QString>
#include <QTime>
#include <algorithm>
#include <chrono>
#include <string>
#include <utility>
#include <vector>

namespace cppwiki::calendar {
namespace {

constexpr int kMaxOccurrences = 100000;

auto QStr(std::string_view value) -> QString {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

auto IsExcluded(const document::CalendarEventDocument& event, const std::string& occurrence_start)
    -> bool {
  return std::find(event.recurrence.exclusions.begin(), event.recurrence.exclusions.end(),
                   occurrence_start) != event.recurrence.exclusions.end();
}

auto MakeOccurrence(const std::string& document_id, const document::CalendarEventDocument& event,
                    const QDateTime& start, std::vector<CalendarOccurrence>* occurrences) -> bool {
  const auto event_start = ParseCalendarDateTime(event.start);
  const auto event_end = ParseCalendarDateTime(event.end);
  if (!event_start.isValid() || !event_end.isValid()) {
    return false;
  }
  const auto occurrence_key = FormatCalendarDateTime(start);
  if (IsExcluded(event, occurrence_key)) {
    return true;
  }
  const auto duration = event_start.msecsTo(event_end);
  occurrences->push_back(CalendarOccurrence{
      .document_id = document_id,
      .occurrence_start = occurrence_key,
      .start = start,
      .end = start.addMSecs(duration),
      .event = event,
  });
  return true;
}

auto OccurrenceWithinRange(const CalendarOccurrence& occurrence, const QDateTime& range_start,
                           const QDateTime& range_end) -> bool {
  return occurrence.end > range_start && occurrence.start < range_end;
}

}  // namespace

auto ParseCalendarDateTime(std::string_view value) -> QDateTime {
  const auto text = QStr(value);
  auto parsed = QDateTime::fromString(text, Qt::ISODate);
  if (!parsed.isValid()) {
    parsed = QDateTime::fromString(text, Qt::ISODateWithMs);
  }
  return parsed;
}

auto FormatCalendarDateTime(const QDateTime& value) -> std::string {
  return value.toString(QStringLiteral("yyyy-MM-ddTHH:mm:ss")).toStdString();
}

auto ExpandOccurrences(const std::string& document_id, const document::CalendarEventDocument& event,
                       const QDateTime& range_start, const QDateTime& range_end)
    -> std::vector<CalendarOccurrence> {
  std::vector<CalendarOccurrence> occurrences;
  const auto event_start = ParseCalendarDateTime(event.start);
  const auto event_end = ParseCalendarDateTime(event.end);
  if (!event_start.isValid() || !event_end.isValid() || !range_start.isValid() ||
      !range_end.isValid() || !(range_start < range_end)) {
    return occurrences;
  }

  const auto until_date = event.recurrence.until.empty()
                              ? QDate()
                              : QDate::fromString(QStr(event.recurrence.until), Qt::ISODate);
  const auto past_until = [&until_date](const QDate& date) {
    return until_date.isValid() && date > until_date;
  };

  if (event.recurrence.frequency == document::CalendarRecurrenceFrequency::kNone) {
    std::vector<CalendarOccurrence> candidate;
    if (MakeOccurrence(document_id, event, event_start, &candidate) && !candidate.empty() &&
        OccurrenceWithinRange(candidate.front(), range_start, range_end)) {
      occurrences.push_back(std::move(candidate.front()));
    }
    return occurrences;
  }

  const auto interval = std::max(1, event.recurrence.interval);
  int produced = 0;

  const auto add_date_occurrence = [&](const QDate& date) -> bool {
    if (date < event_start.date() || past_until(date)) {
      return true;
    }
    const auto start = QDateTime(date, event_start.time());
    std::vector<CalendarOccurrence> candidate;
    if (!MakeOccurrence(document_id, event, start, &candidate)) {
      return false;
    }
    ++produced;
    if (!candidate.empty() && OccurrenceWithinRange(candidate.front(), range_start, range_end)) {
      occurrences.push_back(std::move(candidate.front()));
    }
    return produced < kMaxOccurrences;
  };

  switch (event.recurrence.frequency) {
    case document::CalendarRecurrenceFrequency::kNone:
      break;
    case document::CalendarRecurrenceFrequency::kDaily: {
      for (int step = 0; step < kMaxOccurrences; ++step) {
        const auto date = event_start.date().addDays(step * interval);
        if (past_until(date) || date >= range_end.date().addDays(2)) {
          break;
        }
        if (!add_date_occurrence(date)) {
          break;
        }
      }
      break;
    }
    case document::CalendarRecurrenceFrequency::kWeekly: {
      std::vector<int> weekdays = event.recurrence.weekdays;
      if (weekdays.empty()) {
        weekdays.push_back(event_start.date().dayOfWeek());
      }
      std::sort(weekdays.begin(), weekdays.end());
      weekdays.erase(std::unique(weekdays.begin(), weekdays.end()), weekdays.end());
      const auto week_start = event_start.date().addDays(-(event_start.date().dayOfWeek() - 1));
      for (int week = 0; week < kMaxOccurrences; ++week) {
        const auto first_day = week_start.addDays(week * interval * 7);
        if (past_until(first_day) || first_day > range_end.date()) {
          break;
        }
        for (const auto weekday : weekdays) {
          const auto date = first_day.addDays(weekday - 1);
          if (date < event_start.date() || past_until(date)) {
            continue;
          }
          if (!add_date_occurrence(date)) {
            break;
          }
        }
        if (produced >= kMaxOccurrences) {
          break;
        }
      }
      break;
    }
    case document::CalendarRecurrenceFrequency::kMonthly: {
      for (int step = 0; step < kMaxOccurrences; ++step) {
        const auto month_date = event_start.date().addMonths(step * interval);
        if (!month_date.isValid() || past_until(month_date)) {
          break;
        }
        const auto date = QDate(month_date.year(), month_date.month(), event_start.date().day());
        if (!date.isValid()) {
          continue;
        }
        if (date >= range_end.date().addDays(2)) {
          break;
        }
        if (!add_date_occurrence(date)) {
          break;
        }
      }
      break;
    }
    case document::CalendarRecurrenceFrequency::kYearly: {
      for (int step = 0; step < kMaxOccurrences; ++step) {
        const auto year_date = event_start.date().addYears(step * interval);
        if (!year_date.isValid() || past_until(year_date)) {
          break;
        }
        const auto date =
            QDate(year_date.year(), event_start.date().month(), event_start.date().day());
        if (!date.isValid()) {
          continue;
        }
        if (date >= range_end.date().addDays(2)) {
          break;
        }
        if (!add_date_occurrence(date)) {
          break;
        }
      }
      break;
    }
  }
  return occurrences;
}

auto HasOccurrenceBefore(const document::CalendarEventDocument& event, const QDateTime& before)
    -> bool {
  if (!before.isValid()) {
    return false;
  }
  const auto start = ParseCalendarDateTime(event.start);
  if (!start.isValid() || !(start < before)) {
    return false;
  }
  auto range_end = before;
  if (event.recurrence.frequency == document::CalendarRecurrenceFrequency::kNone) {
    return true;
  }
  const auto occurrences = ExpandOccurrences("", event, start, range_end);
  return !occurrences.empty();
}

}  // namespace cppwiki::calendar
