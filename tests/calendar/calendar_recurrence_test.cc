#include "calendar/calendar_recurrence.h"

#include <QDateTime>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace calendar = cppwiki::calendar;
namespace document = cppwiki::document;

void Require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

auto Event() -> document::CalendarEventDocument {
  document::CalendarEventDocument event;
  event.title = "Session";
  event.start = "2026-01-05T09:00:00";
  event.end = "2026-01-05T10:00:00";
  return event;
}

auto Dates(const std::vector<calendar::CalendarOccurrence>& occurrences)
    -> std::vector<std::string> {
  std::vector<std::string> dates;
  for (const auto& occurrence : occurrences) {
    dates.push_back(occurrence.start.toString(QStringLiteral("yyyy-MM-dd")).toStdString());
  }
  return dates;
}

void TestNonRecurringAndOverlap() {
  auto event = Event();
  const auto occurrences =
      calendar::ExpandOccurrences("event-1", event, QDateTime(QDate(2026, 1, 5), QTime(9, 30)),
                                  QDateTime(QDate(2026, 1, 6), QTime(0, 0)));
  Require(occurrences.size() == 1 && occurrences[0].document_id == "event-1" &&
              occurrences[0].occurrence_start == "2026-01-05T09:00:00",
          "a non-recurring event overlapping the range should be returned once");
  Require(calendar::ExpandOccurrences("event-1", event, QDateTime(QDate(2026, 1, 6), QTime(0, 0)),
                                      QDateTime(QDate(2026, 1, 7), QTime(0, 0)))
              .empty(),
          "a non-recurring event outside the range should not be returned");
}

void TestDailyWithIntervalAndUntil() {
  auto event = Event();
  event.start = "2026-01-01T09:00:00";
  event.end = "2026-01-01T10:00:00";
  event.recurrence.frequency = document::CalendarRecurrenceFrequency::kDaily;
  event.recurrence.interval = 2;
  event.recurrence.until = "2026-01-07";
  const auto occurrences =
      calendar::ExpandOccurrences("event-daily", event, QDateTime(QDate(2026, 1, 1), QTime(0, 0)),
                                  QDateTime(QDate(2026, 1, 10), QTime(0, 0)));
  Require(Dates(occurrences) ==
              std::vector<std::string>({"2026-01-01", "2026-01-03", "2026-01-05", "2026-01-07"}),
          "daily recurrence should honor interval and inclusive until date");
}

void TestWeeklyWeekdaysAndExclusions() {
  auto event = Event();
  event.recurrence.frequency = document::CalendarRecurrenceFrequency::kWeekly;
  event.recurrence.weekdays = {3, 1};
  event.recurrence.exclusions = {"2026-01-07T09:00:00"};
  const auto occurrences =
      calendar::ExpandOccurrences("event-weekly", event, QDateTime(QDate(2026, 1, 1), QTime(0, 0)),
                                  QDateTime(QDate(2026, 1, 20), QTime(0, 0)));
  Require(Dates(occurrences) ==
              std::vector<std::string>({"2026-01-05", "2026-01-12", "2026-01-14", "2026-01-19"}),
          "weekly recurrence should expand sorted weekdays and skip exclusions");
}

void TestMonthlyYearlyAndHasBefore() {
  auto event = Event();
  event.start = "2026-01-31T09:00:00";
  event.end = "2026-01-31T10:00:00";
  event.recurrence.frequency = document::CalendarRecurrenceFrequency::kMonthly;
  event.recurrence.until = "2026-04-30";
  auto occurrences =
      calendar::ExpandOccurrences("event-monthly", event, QDateTime(QDate(2026, 1, 1), QTime(0, 0)),
                                  QDateTime(QDate(2026, 5, 1), QTime(0, 0)));
  Require(Dates(occurrences) == std::vector<std::string>({"2026-01-31", "2026-03-31"}),
          "monthly recurrence should skip months without the anchor day");

  event.start = "2024-03-01T09:00:00";
  event.end = "2024-03-01T10:00:00";
  event.recurrence.frequency = document::CalendarRecurrenceFrequency::kYearly;
  event.recurrence.until = "2027-03-01";
  occurrences =
      calendar::ExpandOccurrences("event-yearly", event, QDateTime(QDate(2024, 1, 1), QTime(0, 0)),
                                  QDateTime(QDate(2028, 1, 1), QTime(0, 0)));
  Require(Dates(occurrences) ==
              std::vector<std::string>({"2024-03-01", "2025-03-01", "2026-03-01", "2027-03-01"}),
          "yearly recurrence should step by the interval");

  event.recurrence.frequency = document::CalendarRecurrenceFrequency::kWeekly;
  event.recurrence.weekdays = {1, 3};
  Require(!calendar::HasOccurrenceBefore(event, QDateTime(QDate(2024, 3, 1), QTime(0, 0))),
          "a weekly series has no occurrence before its first anchor");
  Require(calendar::HasOccurrenceBefore(event, QDateTime(QDate(2024, 3, 5), QTime(0, 0))),
          "a weekly series should report an occurrence before a later date");
}

}  // namespace

int main() {
  TestNonRecurringAndOverlap();
  TestDailyWithIntervalAndUntil();
  TestWeeklyWeekdaysAndExclusions();
  TestMonthlyYearlyAndHasBefore();
  std::cout << "calendar recurrence tests passed\n";
  return EXIT_SUCCESS;
}
