#include "calendar/calendar_service.h"

#include <QDateTime>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "calendar/calendar_recurrence.h"
#include "plugins/api/services.h"
#include "storage/document_access.h"
#include "storage/file_document_repository.h"

namespace {

namespace calendar = cppwiki::calendar;
namespace document = cppwiki::document;
namespace storage = cppwiki::storage;

void Require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

auto MakeRepository(std::string_view name) -> std::shared_ptr<storage::FileDocumentRepository> {
  const auto directory = std::filesystem::temp_directory_path() / std::string(name);
  std::filesystem::remove_all(directory);
  return std::make_shared<storage::FileDocumentRepository>(
      storage::FileDocumentRepositoryOptions{.storage_directory = directory});
}

auto StartOf(QDate date, QTime time = QTime(9, 0)) -> QDateTime {
  return QDateTime(date, time);
}

auto EventDates(const std::vector<calendar::CalendarOccurrence>& occurrences,
                std::string_view title) -> std::vector<std::string> {
  std::vector<std::string> dates;
  for (const auto& occurrence : occurrences) {
    if (occurrence.event.title == title) {
      dates.push_back(occurrence.start.toString(QStringLiteral("yyyy-MM-dd")).toStdString());
    }
  }
  return dates;
}

auto ExpandAll(calendar::CalendarService& service, const QDateTime& start, const QDateTime& end,
               std::string* error) -> std::vector<calendar::CalendarOccurrence> {
  std::vector<calendar::CalendarOccurrence> result;
  for (const auto& entry : service.LoadEvents(error)) {
    auto occurrences = calendar::ExpandOccurrences(entry.id, entry.document, start, end);
    result.insert(result.end(), std::make_move_iterator(occurrences.begin()),
                  std::make_move_iterator(occurrences.end()));
  }
  return result;
}

auto MakeSeries() -> document::CalendarEventDocument {
  document::CalendarEventDocument event;
  event.title = "Client series";
  event.description = "Weekly client work";
  event.kind = document::CalendarEventKind::kWork;
  event.start = "2026-01-05T09:00:00";
  event.end = "2026-01-05T10:00:00";
  event.recurrence.frequency = document::CalendarRecurrenceFrequency::kWeekly;
  event.recurrence.weekdays = {1, 3};
  event.recurrence.until = "2026-01-31";
  event.participants = {{.type = document::CalendarParticipantType::kClient, .id = "client-1"}};
  (void)StartOf;
  return event;
}

void TestContactCrud() {
  const auto repository = MakeRepository("cppwiki-calendar-contacts-test");
  storage::RepositoryDocumentAccess access(repository);
  calendar::CalendarService service(access, "default");
  std::string error;

  document::ClientProfileDocument client;
  client.name = "Alice";
  client.email = "alice@example.com";
  client.notes = "Prefers mornings";
  const auto client_id = service.CreateClient(client, &error);
  Require(client_id.has_value(), "a client should be created: " + error);

  document::ColleagueProfileDocument colleague;
  colleague.name = "Bob";
  colleague.email = "bob@example.com";
  const auto colleague_id = service.CreateColleague(colleague, &error);
  Require(colleague_id.has_value(), "a colleague should be created: " + error);

  document::ColleagueGroupDocument group;
  group.name = "Tuesday team";
  group.member_ids = {*colleague_id};
  const auto group_id = service.CreateGroup(group, &error);
  Require(group_id.has_value(), "a group should be created: " + error);

  auto clients = service.LoadClients(&error);
  auto colleagues = service.LoadColleagues(&error);
  auto groups = service.LoadGroups(&error);
  Require(clients.size() == 1 && clients[0].document.name == "Alice",
          "the client should be loadable");
  Require(colleagues.size() == 1 && colleagues[0].document.name == "Bob",
          "the colleague should be loadable");
  Require(groups.size() == 1 &&
              groups[0].document.member_ids == std::vector<std::string>{*colleague_id},
          "the group should be loadable with its colleague membership");

  client.name = "Alice Updated";
  Require(service.UpdateClient(*client_id, client, &error), "the client should update: " + error);
  clients = service.LoadClients(&error);
  Require(clients.size() == 1 && clients[0].document.name == "Alice Updated",
          "the client update should persist");

  group.member_ids.clear();
  Require(service.UpdateGroup(*group_id, group, &error), "the group should update: " + error);
  groups = service.LoadGroups(&error);
  Require(groups.size() == 1 && groups[0].document.member_ids.empty(),
          "the group membership update should persist");

  Require(service.DeleteClient(*client_id, &error), "the client should soft-delete: " + error);
  Require(service.DeleteColleague(*colleague_id, &error),
          "the colleague should soft-delete: " + error);
  Require(service.DeleteGroup(*group_id, &error), "the group should soft-delete: " + error);
  Require(service.LoadClients(&error).empty() && service.LoadColleagues(&error).empty() &&
              service.LoadGroups(&error).empty(),
          "deleted contacts should leave the live calendar view");
}

void TestEventAndSeriesEdits() {
  const auto repository = MakeRepository("cppwiki-calendar-events-test");
  storage::RepositoryDocumentAccess access(repository);
  calendar::CalendarService service(access, "default");
  std::string error;

  const auto series_id = service.CreateEvent(MakeSeries(), &error);
  Require(series_id.has_value(), "the series should be created: " + error);
  const auto month_start = StartOf(QDate(2026, 1, 1), QTime(0, 0));
  const auto month_end = StartOf(QDate(2026, 2, 1), QTime(0, 0));
  auto occurrences = ExpandAll(service, month_start, month_end, &error);
  Require(EventDates(occurrences, "Client series") ==
              std::vector<std::string>({"2026-01-05", "2026-01-07", "2026-01-12", "2026-01-14",
                                        "2026-01-19", "2026-01-21", "2026-01-26", "2026-01-28"}),
          "the weekly series should expand in January");

  // This occurrence: a standalone document plus an exclusion in the original series.
  auto this_only = MakeSeries();
  this_only.title = "This-only session";
  this_only.start = "2026-01-12T09:00:00";
  this_only.end = "2026-01-12T10:00:00";
  Require(service.UpdateEvent(*series_id, this_only, calendar::EventEditScope::kThisOccurrence,
                              "2026-01-12T09:00:00", &error),
          "this-occurrence edit should succeed: " + error);
  occurrences = ExpandAll(service, month_start, month_end, &error);
  Require(EventDates(occurrences, "Client series") ==
              std::vector<std::string>({"2026-01-05", "2026-01-07", "2026-01-14", "2026-01-19",
                                        "2026-01-21", "2026-01-26", "2026-01-28"}),
          "the original series should exclude the edited occurrence");
  Require(EventDates(occurrences, "This-only session") == std::vector<std::string>({"2026-01-12"}),
          "the standalone occurrence should appear exactly once");

  // This and future: shorten the original series and create a new series.
  auto future = MakeSeries();
  future.title = "Future series";
  future.start = "2026-01-19T09:00:00";
  future.end = "2026-01-19T10:00:00";
  Require(service.UpdateEvent(*series_id, future, calendar::EventEditScope::kThisAndFuture,
                              "2026-01-19T09:00:00", &error),
          "this-and-future edit should succeed: " + error);
  occurrences = ExpandAll(service, month_start, month_end, &error);
  Require(EventDates(occurrences, "Client series") ==
              std::vector<std::string>({"2026-01-05", "2026-01-07", "2026-01-14"}),
          "the original series should stop before the split occurrence");
  Require(EventDates(occurrences, "Future series") ==
              std::vector<std::string>({"2026-01-19", "2026-01-21", "2026-01-26", "2026-01-28"}),
          "the new series should start at the split occurrence");

  std::string future_id;
  for (const auto& entry : service.LoadEvents(&error)) {
    if (entry.document.title == "Future series") {
      future_id = entry.id;
    }
  }
  Require(!future_id.empty(), "the future series should be loadable by id");

  Require(service.DeleteEvent(future_id, calendar::EventEditScope::kThisOccurrence,
                              "2026-01-21T09:00:00", &error),
          "this-occurrence delete should succeed: " + error);
  occurrences = ExpandAll(service, month_start, month_end, &error);
  Require(EventDates(occurrences, "Future series") ==
              std::vector<std::string>({"2026-01-19", "2026-01-26", "2026-01-28"}),
          "deleting one occurrence should add an exclusion");

  Require(service.DeleteEvent(future_id, calendar::EventEditScope::kThisAndFuture,
                              "2026-01-26T09:00:00", &error),
          "this-and-future delete should succeed: " + error);
  occurrences = ExpandAll(service, month_start, month_end, &error);
  Require(EventDates(occurrences, "Future series") == std::vector<std::string>({"2026-01-19"}),
          "deleting this and future should truncate the series");

  Require(service.DeleteEvent(future_id, calendar::EventEditScope::kWholeSeries, "", &error),
          "whole-series delete should succeed: " + error);
  occurrences = ExpandAll(service, month_start, month_end, &error);
  Require(EventDates(occurrences, "Future series").empty(),
          "whole-series delete should remove the series from the live view");

  for (const auto& entry : service.LoadEvents(&error)) {
    Require(entry.id != future_id, "the deleted series should not be live");
  }
}

void TestThisAndFutureFromFirstOccurrenceTrashesOriginal() {
  const auto repository = MakeRepository("cppwiki-calendar-first-split-test");
  storage::RepositoryDocumentAccess access(repository);
  calendar::CalendarService service(access, "default");
  std::string error;
  const auto series_id = service.CreateEvent(MakeSeries(), &error);
  Require(series_id.has_value(), "the series should be created: " + error);
  auto future = MakeSeries();
  future.title = "Split from first";
  Require(service.UpdateEvent(*series_id, future, calendar::EventEditScope::kThisAndFuture,
                              "2026-01-05T09:00:00", &error),
          "splitting at the first occurrence should succeed: " + error);
  const auto occurrences = ExpandAll(service, StartOf(QDate(2026, 1, 1), QTime(0, 0)),
                                     StartOf(QDate(2026, 2, 1), QTime(0, 0)), &error);
  Require(EventDates(occurrences, "Client series").empty(),
          "the old series should be soft-deleted when the split has no prefix");
  Require(EventDates(occurrences, "Split from first") ==
              std::vector<std::string>({"2026-01-05", "2026-01-07", "2026-01-12", "2026-01-14",
                                        "2026-01-19", "2026-01-21", "2026-01-26", "2026-01-28"}),
          "the new series should carry the whole schedule");
}

void TestThisOccurrenceCanMoveOutsideTheSeriesWindow() {
  const auto repository = MakeRepository("cppwiki-calendar-move-occurrence-test");
  storage::RepositoryDocumentAccess access(repository);
  calendar::CalendarService service(access, "default");
  std::string error;
  const auto series_id = service.CreateEvent(MakeSeries(), &error);
  Require(series_id.has_value(), "the series should be created: " + error);
  auto moved = MakeSeries();
  moved.title = "Moved occurrence";
  moved.start = "2026-02-10T09:00:00";
  moved.end = "2026-02-10T10:00:00";
  Require(service.UpdateEvent(*series_id, moved, calendar::EventEditScope::kThisOccurrence,
                              "2026-01-05T09:00:00", &error),
          "a single occurrence should be movable past the original until date: " + error);
  const auto occurrences = ExpandAll(service, StartOf(QDate(2026, 1, 1), QTime(0, 0)),
                                     StartOf(QDate(2026, 3, 1), QTime(0, 0)), &error);
  Require(EventDates(occurrences, "Moved occurrence") == std::vector<std::string>({"2026-02-10"}),
          "the moved occurrence should be a standalone event outside the old series");
  Require(EventDates(occurrences, "Client series") ==
              std::vector<std::string>({"2026-01-07", "2026-01-12", "2026-01-14", "2026-01-19",
                                        "2026-01-21", "2026-01-26", "2026-01-28"}),
          "the original series should exclude the moved occurrence");
}

}  // namespace

int main() {
  TestContactCrud();
  TestEventAndSeriesEdits();
  TestThisAndFutureFromFirstOccurrenceTrashesOriginal();
  TestThisOccurrenceCanMoveOutsideTheSeriesWindow();
  std::cout << "calendar service tests passed\n";
  return EXIT_SUCCESS;
}
