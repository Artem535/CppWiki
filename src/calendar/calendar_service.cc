#include "calendar/calendar_service.h"

#include <QDateTime>
#include <QString>
#include <QUuid>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "calendar/calendar_recurrence.h"

namespace cppwiki::calendar {
namespace {

constexpr std::string_view kEventKind = "calendarEvent";
constexpr std::string_view kClientKind = "clientProfile";
constexpr std::string_view kColleagueKind = "colleagueProfile";
constexpr std::string_view kGroupKind = "colleagueGroup";
constexpr std::string_view kAuthor = "cppwiki.calendar";

auto NewId(std::string_view prefix) -> std::string {
  return std::string(prefix) + QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
}

auto QStr(std::string_view value) -> QString {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

void SetError(std::string* error, std::string message) {
  if (error != nullptr) {
    *error = std::move(message);
  }
}

auto IsWorkspaceEntry(const plugins::DocumentAccessEntry& entry, std::string_view kind,
                      const std::string& workspace_id) -> bool {
  return entry.kind == kind && entry.workspace_id == workspace_id;
}

auto SaveDocument(plugins::IDocumentAccess& documents, std::string_view kind, std::string id,
                  std::string title, std::string workspace_id, std::string body,
                  std::optional<std::int64_t> expected_version, std::string* error) -> bool {
  plugins::DocumentWrite write;
  write.id = std::move(id);
  write.kind = std::string(kind);
  write.title = std::move(title);
  write.workspace_id = std::move(workspace_id);
  write.body = std::move(body);
  write.expected_content_version = expected_version;
  write.updated_by = std::string(kAuthor);
  if (!documents.Save(write)) {
    if (expected_version.has_value()) {
      SetError(error, "The calendar document was modified or removed while editing.");
    } else {
      SetError(error, "Could not save the calendar document.");
    }
    return false;
  }
  return true;
}

auto TrashDocument(plugins::IDocumentAccess& documents, std::string_view kind, std::string id,
                   std::string* error) -> bool {
  if (!documents.Trash(kind, id)) {
    SetError(error, "Could not move the calendar document to trash.");
    return false;
  }
  return true;
}

template <typename Entry, typename Parser>
auto LoadEntries(plugins::IDocumentAccess& documents, std::string_view kind,
                 const std::string& workspace_id, Parser parser, std::string* error)
    -> std::vector<Entry> {
  std::vector<Entry> entries;
  for (const auto& entry : documents.ListDocuments()) {
    if (!IsWorkspaceEntry(entry, kind, workspace_id)) {
      continue;
    }
    const auto body = documents.Read(kind, entry.id);
    if (!body) {
      SetError(error, "Could not read a calendar document.");
      continue;
    }
    Entry loaded;
    loaded.id = entry.id;
    loaded.content_version = entry.content_version;
    if (!parser(std::string_view(*body), &loaded.document, error)) {
      continue;
    }
    entries.push_back(std::move(loaded));
  }
  return entries;
}

template <typename Entry, typename Parser>
auto FindEntry(plugins::IDocumentAccess& documents, std::string_view kind,
               const std::string& workspace_id, std::string_view id, Parser parser,
               std::string* error) -> std::optional<Entry> {
  for (const auto& entry : documents.ListDocuments()) {
    if (std::string_view(entry.id) != id || !IsWorkspaceEntry(entry, kind, workspace_id)) {
      continue;
    }
    const auto body = documents.Read(kind, entry.id);
    if (!body) {
      SetError(error, "Could not read the calendar document.");
      return std::nullopt;
    }
    Entry loaded;
    loaded.id = entry.id;
    loaded.content_version = entry.content_version;
    if (!parser(std::string_view(*body), &loaded.document, error)) {
      return std::nullopt;
    }
    return loaded;
  }
  SetError(error, "The calendar document was not found.");
  return std::nullopt;
}

}  // namespace

CalendarService::CalendarService(plugins::IDocumentAccess& documents, std::string workspace_id)
    : documents_(documents),
      workspace_id_(workspace_id.empty() ? "default" : std::move(workspace_id)) {}

auto CalendarService::WorkspaceId() const -> const std::string& {
  return workspace_id_;
}

auto CalendarService::LoadEvents(std::string* error) const -> std::vector<CalendarEventEntry> {
  return LoadEntries<CalendarEventEntry>(
      documents_, kEventKind, workspace_id_,
      [](std::string_view body, document::CalendarEventDocument* document,
         std::string* parser_error) {
        return document::ParseCalendarEventDocument(body, document, parser_error);
      },
      error);
}

auto CalendarService::LoadClients(std::string* error) const -> std::vector<ClientProfileEntry> {
  return LoadEntries<ClientProfileEntry>(
      documents_, kClientKind, workspace_id_,
      [](std::string_view body, document::ClientProfileDocument* document,
         std::string* parser_error) {
        return document::ParseClientProfileDocument(body, document, parser_error);
      },
      error);
}

auto CalendarService::LoadColleagues(std::string* error) const
    -> std::vector<ColleagueProfileEntry> {
  return LoadEntries<ColleagueProfileEntry>(
      documents_, kColleagueKind, workspace_id_,
      [](std::string_view body, document::ColleagueProfileDocument* document,
         std::string* parser_error) {
        return document::ParseColleagueProfileDocument(body, document, parser_error);
      },
      error);
}

auto CalendarService::LoadGroups(std::string* error) const -> std::vector<ColleagueGroupEntry> {
  return LoadEntries<ColleagueGroupEntry>(
      documents_, kGroupKind, workspace_id_,
      [](std::string_view body, document::ColleagueGroupDocument* document,
         std::string* parser_error) {
        return document::ParseColleagueGroupDocument(body, document, parser_error);
      },
      error);
}

auto CalendarService::CreateEvent(const document::CalendarEventDocument& event, std::string* error)
    -> std::optional<std::string> {
  const auto validation =
      document::ValidateCalendarEventSnapshotJson(document::SerializeCalendarEventDocument(event));
  if (validation.error.has_value()) {
    SetError(error, validation.error->message);
    return std::nullopt;
  }
  auto id = NewId("calendar-event-");
  if (!SaveDocument(documents_, kEventKind, id, event.title, workspace_id_,
                    document::SerializeCalendarEventDocument(event).toStdString(), std::nullopt,
                    error)) {
    return std::nullopt;
  }
  return id;
}

auto CalendarService::UpdateEvent(std::string_view id, const document::CalendarEventDocument& event,
                                  EventEditScope scope, std::string_view occurrence_start,
                                  std::string* error) -> bool {
  // A single-occurrence edit creates a standalone event; its recurrence is ignored, so an old
  // series' until date must not reject a rescheduled occurrence.
  auto normalized = event;
  if (scope == EventEditScope::kThisOccurrence) {
    normalized.recurrence = document::CalendarRecurrence{};
  }
  const auto validation = document::ValidateCalendarEventSnapshotJson(
      document::SerializeCalendarEventDocument(normalized));
  if (validation.error.has_value()) {
    SetError(error, validation.error->message);
    return false;
  }
  auto current = FindEntry<CalendarEventEntry>(
      documents_, kEventKind, workspace_id_, id,
      [](std::string_view body, document::CalendarEventDocument* document,
         std::string* parser_error) {
        return document::ParseCalendarEventDocument(body, document, parser_error);
      },
      error);
  if (!current) {
    return false;
  }
  if (current->document.recurrence.frequency == document::CalendarRecurrenceFrequency::kNone ||
      scope == EventEditScope::kWholeSeries) {
    return SaveDocument(documents_, kEventKind, current->id, event.title, workspace_id_,
                        document::SerializeCalendarEventDocument(event).toStdString(),
                        current->content_version, error);
  }

  const auto occurrence_time = ParseCalendarDateTime(occurrence_start);
  if (!occurrence_time.isValid()) {
    SetError(error, "The selected occurrence has an invalid start time.");
    return false;
  }

  if (scope == EventEditScope::kThisOccurrence) {
    auto standalone = normalized;
    const auto standalone_id = NewId("calendar-event-");
    if (!SaveDocument(documents_, kEventKind, standalone_id, standalone.title, workspace_id_,
                      document::SerializeCalendarEventDocument(standalone).toStdString(),
                      std::nullopt, error)) {
      return false;
    }
    auto series = current->document;
    series.recurrence.exclusions.push_back(std::string(occurrence_start));
    if (!SaveDocument(documents_, kEventKind, current->id, series.title, workspace_id_,
                      document::SerializeCalendarEventDocument(series).toStdString(),
                      current->content_version, error)) {
      (void)documents_.Trash(kEventKind, standalone_id);
      return false;
    }
    return true;
  }

  // This and future: create the new series first, then shorten (or remove) the old prefix.
  const auto new_series_id = NewId("calendar-event-");
  if (!SaveDocument(documents_, kEventKind, new_series_id, event.title, workspace_id_,
                    document::SerializeCalendarEventDocument(event).toStdString(), std::nullopt,
                    error)) {
    return false;
  }
  if (!HasOccurrenceBefore(current->document, occurrence_time)) {
    if (!TrashDocument(documents_, kEventKind, current->id, error)) {
      (void)documents_.Trash(kEventKind, new_series_id);
      return false;
    }
    return true;
  }
  auto prefix = current->document;
  prefix.recurrence.until = occurrence_time.date().addDays(-1).toString(Qt::ISODate).toStdString();
  if (!SaveDocument(documents_, kEventKind, current->id, prefix.title, workspace_id_,
                    document::SerializeCalendarEventDocument(prefix).toStdString(),
                    current->content_version, error)) {
    (void)documents_.Trash(kEventKind, new_series_id);
    return false;
  }
  return true;
}

auto CalendarService::DeleteEvent(std::string_view id, EventEditScope scope,
                                  std::string_view occurrence_start, std::string* error) -> bool {
  auto current = FindEntry<CalendarEventEntry>(
      documents_, kEventKind, workspace_id_, id,
      [](std::string_view body, document::CalendarEventDocument* document,
         std::string* parser_error) {
        return document::ParseCalendarEventDocument(body, document, parser_error);
      },
      error);
  if (!current) {
    return false;
  }
  if (current->document.recurrence.frequency == document::CalendarRecurrenceFrequency::kNone ||
      scope == EventEditScope::kWholeSeries) {
    return TrashDocument(documents_, kEventKind, current->id, error);
  }
  const auto occurrence_time = ParseCalendarDateTime(occurrence_start);
  if (!occurrence_time.isValid()) {
    SetError(error, "The selected occurrence has an invalid start time.");
    return false;
  }
  if (scope == EventEditScope::kThisOccurrence) {
    auto series = current->document;
    series.recurrence.exclusions.push_back(std::string(occurrence_start));
    return SaveDocument(documents_, kEventKind, current->id, series.title, workspace_id_,
                        document::SerializeCalendarEventDocument(series).toStdString(),
                        current->content_version, error);
  }
  if (!HasOccurrenceBefore(current->document, occurrence_time)) {
    return TrashDocument(documents_, kEventKind, current->id, error);
  }
  auto prefix = current->document;
  prefix.recurrence.until = occurrence_time.date().addDays(-1).toString(Qt::ISODate).toStdString();
  return SaveDocument(documents_, kEventKind, current->id, prefix.title, workspace_id_,
                      document::SerializeCalendarEventDocument(prefix).toStdString(),
                      current->content_version, error);
}

auto CalendarService::CreateClient(const document::ClientProfileDocument& client,
                                   std::string* error) -> std::optional<std::string> {
  const auto body = document::SerializeClientProfileDocument(client);
  if (document::ValidateClientProfileSnapshotJson(body).error.has_value()) {
    SetError(error, "A client profile needs a name.");
    return std::nullopt;
  }
  auto id = NewId("calendar-client-");
  if (!SaveDocument(documents_, kClientKind, id, client.name, workspace_id_, body.toStdString(),
                    std::nullopt, error)) {
    return std::nullopt;
  }
  return id;
}

auto CalendarService::UpdateClient(std::string_view id,
                                   const document::ClientProfileDocument& client,
                                   std::string* error) -> bool {
  const auto body = document::SerializeClientProfileDocument(client);
  if (document::ValidateClientProfileSnapshotJson(body).error.has_value()) {
    SetError(error, "A client profile needs a name.");
    return false;
  }
  auto current = FindEntry<ClientProfileEntry>(
      documents_, kClientKind, workspace_id_, id,
      [](std::string_view snapshot, document::ClientProfileDocument* document,
         std::string* parser_error) {
        return document::ParseClientProfileDocument(snapshot, document, parser_error);
      },
      error);
  if (!current) {
    return false;
  }
  return SaveDocument(documents_, kClientKind, current->id, client.name, workspace_id_,
                      body.toStdString(), current->content_version, error);
}

auto CalendarService::DeleteClient(std::string_view id, std::string* error) -> bool {
  return TrashDocument(documents_, kClientKind, std::string(id), error);
}

auto CalendarService::CreateColleague(const document::ColleagueProfileDocument& colleague,
                                      std::string* error) -> std::optional<std::string> {
  const auto body = document::SerializeColleagueProfileDocument(colleague);
  if (document::ValidateColleagueProfileSnapshotJson(body).error.has_value()) {
    SetError(error, "A colleague profile needs a name.");
    return std::nullopt;
  }
  auto id = NewId("calendar-colleague-");
  if (!SaveDocument(documents_, kColleagueKind, id, colleague.name, workspace_id_,
                    body.toStdString(), std::nullopt, error)) {
    return std::nullopt;
  }
  return id;
}

auto CalendarService::UpdateColleague(std::string_view id,
                                      const document::ColleagueProfileDocument& colleague,
                                      std::string* error) -> bool {
  const auto body = document::SerializeColleagueProfileDocument(colleague);
  if (document::ValidateColleagueProfileSnapshotJson(body).error.has_value()) {
    SetError(error, "A colleague profile needs a name.");
    return false;
  }
  auto current = FindEntry<ColleagueProfileEntry>(
      documents_, kColleagueKind, workspace_id_, id,
      [](std::string_view snapshot, document::ColleagueProfileDocument* document,
         std::string* parser_error) {
        return document::ParseColleagueProfileDocument(snapshot, document, parser_error);
      },
      error);
  if (!current) {
    return false;
  }
  return SaveDocument(documents_, kColleagueKind, current->id, colleague.name, workspace_id_,
                      body.toStdString(), current->content_version, error);
}

auto CalendarService::DeleteColleague(std::string_view id, std::string* error) -> bool {
  return TrashDocument(documents_, kColleagueKind, std::string(id), error);
}

auto CalendarService::CreateGroup(const document::ColleagueGroupDocument& group, std::string* error)
    -> std::optional<std::string> {
  const auto body = document::SerializeColleagueGroupDocument(group);
  if (document::ValidateColleagueGroupSnapshotJson(body).error.has_value()) {
    SetError(error, "A colleague group needs a name and unique colleague ids.");
    return std::nullopt;
  }
  auto id = NewId("calendar-group-");
  if (!SaveDocument(documents_, kGroupKind, id, group.name, workspace_id_, body.toStdString(),
                    std::nullopt, error)) {
    return std::nullopt;
  }
  return id;
}

auto CalendarService::UpdateGroup(std::string_view id,
                                  const document::ColleagueGroupDocument& group, std::string* error)
    -> bool {
  const auto body = document::SerializeColleagueGroupDocument(group);
  if (document::ValidateColleagueGroupSnapshotJson(body).error.has_value()) {
    SetError(error, "A colleague group needs a name and unique colleague ids.");
    return false;
  }
  auto current = FindEntry<ColleagueGroupEntry>(
      documents_, kGroupKind, workspace_id_, id,
      [](std::string_view snapshot, document::ColleagueGroupDocument* document,
         std::string* parser_error) {
        return document::ParseColleagueGroupDocument(snapshot, document, parser_error);
      },
      error);
  if (!current) {
    return false;
  }
  return SaveDocument(documents_, kGroupKind, current->id, group.name, workspace_id_,
                      body.toStdString(), current->content_version, error);
}

auto CalendarService::DeleteGroup(std::string_view id, std::string* error) -> bool {
  return TrashDocument(documents_, kGroupKind, std::string(id), error);
}

}  // namespace cppwiki::calendar
