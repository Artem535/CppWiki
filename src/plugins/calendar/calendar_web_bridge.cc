#include "plugins/calendar/calendar_web_bridge.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTime>
#include <QTimeZone>
#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "calendar/calendar_recurrence.h"
#include "calendar/calendar_service.h"
#include "document/calendar_entities_schema.h"

namespace cppwiki::plugins::calendar {
namespace {

auto QStr(std::string_view value) -> QString {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

auto JsonOf(const QJsonObject& object) -> QString {
  return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

auto OkObject() -> QJsonObject {
  return QJsonObject{{QStringLiteral("ok"), true}};
}

auto ErrorObject(const std::string& error) -> QJsonObject {
  return QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStr(error)}};
}

auto ObjectFromSerialized(const QByteArray& serialized) -> QJsonObject {
  return QJsonDocument::fromJson(serialized).object();
}

auto ToScope(std::string_view value) -> std::optional<cppwiki::calendar::EventEditScope> {
  if (value == "this") {
    return cppwiki::calendar::EventEditScope::kThisOccurrence;
  }
  if (value == "future") {
    return cppwiki::calendar::EventEditScope::kThisAndFuture;
  }
  if (value == "series") {
    return cppwiki::calendar::EventEditScope::kWholeSeries;
  }
  return std::nullopt;
}

auto SystemTimezone() -> std::string {
  return QString::fromUtf8(QTimeZone::systemTimeZoneId()).toStdString();
}

auto FindEntry(const std::vector<cppwiki::calendar::CalendarEventEntry>& entries,
               std::string_view id) -> const cppwiki::calendar::CalendarEventEntry* {
  const auto found = std::find_if(entries.begin(), entries.end(),
                                  [id](const auto& entry) { return entry.id == id; });
  return found == entries.end() ? nullptr : &*found;
}

auto ParticipantSummary(const cppwiki::calendar::CalendarOccurrence& occurrence,
                        const std::vector<cppwiki::calendar::ClientProfileEntry>& clients,
                        const std::vector<cppwiki::calendar::ColleagueProfileEntry>& colleagues,
                        const std::vector<cppwiki::calendar::ColleagueGroupEntry>& groups)
    -> std::string {
  std::vector<std::string> parts;
  for (const auto& participant : occurrence.event.participants) {
    std::string name;
    if (participant.type == document::CalendarParticipantType::kClient) {
      const auto found =
          std::find_if(clients.begin(), clients.end(),
                       [&participant](const auto& entry) { return entry.id == participant.id; });
      name = found == clients.end() ? participant.id : found->document.name;
    } else if (participant.type == document::CalendarParticipantType::kColleague) {
      const auto found =
          std::find_if(colleagues.begin(), colleagues.end(),
                       [&participant](const auto& entry) { return entry.id == participant.id; });
      name = found == colleagues.end() ? participant.id : found->document.name;
    } else {
      const auto found =
          std::find_if(groups.begin(), groups.end(),
                       [&participant](const auto& entry) { return entry.id == participant.id; });
      name = found == groups.end() ? participant.id : found->document.name;
      if (found != groups.end()) {
        std::vector<std::string> members;
        for (const auto& member_id : found->document.member_ids) {
          const auto member =
              std::find_if(colleagues.begin(), colleagues.end(),
                           [&member_id](const auto& entry) { return entry.id == member_id; });
          members.push_back(member == colleagues.end() ? member_id : member->document.name);
        }
        if (!members.empty()) {
          name += " (";
          for (std::size_t index = 0; index < members.size(); ++index) {
            if (index != 0) {
              name += ", ";
            }
            name += members[index];
          }
          name += ")";
        }
      }
    }
    parts.push_back(std::move(name));
  }
  std::string summary;
  for (std::size_t index = 0; index < parts.size(); ++index) {
    if (index != 0) {
      summary += ", ";
    }
    summary += parts[index];
  }
  return summary;
}

auto OccurrenceToJson(const cppwiki::calendar::CalendarOccurrence& occurrence,
                      const std::vector<cppwiki::calendar::ClientProfileEntry>& clients,
                      const std::vector<cppwiki::calendar::ColleagueProfileEntry>& colleagues,
                      const std::vector<cppwiki::calendar::ColleagueGroupEntry>& groups)
    -> QJsonObject {
  return QJsonObject{
      {QStringLiteral("documentId"), QStr(occurrence.document_id)},
      {QStringLiteral("occurrenceStart"), QStr(occurrence.occurrence_start)},
      {QStringLiteral("start"), QStr(cppwiki::calendar::FormatCalendarDateTime(occurrence.start))},
      {QStringLiteral("end"), QStr(cppwiki::calendar::FormatCalendarDateTime(occurrence.end))},
      {QStringLiteral("title"), QStr(occurrence.event.title)},
      {QStringLiteral("kind"), QStr(document::ToString(occurrence.event.kind))},
      {QStringLiteral("allDay"), occurrence.event.all_day},
      {QStringLiteral("isRecurring"),
       occurrence.event.recurrence.frequency != document::CalendarRecurrenceFrequency::kNone},
      {QStringLiteral("participants"),
       QStr(ParticipantSummary(occurrence, clients, colleagues, groups))},
  };
}

}  // namespace

CalendarWebBridge::CalendarWebBridge(IDocumentAccess& documents, IPluginSettings& settings,
                                     QObject* parent)
    : QObject(parent), documents_(documents), settings_(settings) {
  const auto workspace = settings_.Get("workspace_id");
  service_ = std::make_unique<cppwiki::calendar::CalendarService>(
      documents_, workspace.value_or(std::string("default")));
  current_month_ = QDate::currentDate();
  current_month_ = QDate(current_month_.year(), current_month_.month(), 1);
  selected_date_ = QDate::currentDate();
}

CalendarWebBridge::~CalendarWebBridge() = default;

auto CalendarWebBridge::getState() -> QString {
  std::string error;
  const auto events = service_->LoadEvents(&error);
  const auto clients = service_->LoadClients(&error);
  const auto colleagues = service_->LoadColleagues(&error);
  const auto groups = service_->LoadGroups(&error);

  const auto first_day = QDate(current_month_.year(), current_month_.month(), 1);
  const auto grid_start = first_day.addDays(-(first_day.dayOfWeek() - 1));
  const auto range_start = QDateTime(grid_start, QTime(0, 0));
  const auto range_end = QDateTime(grid_start.addDays(42), QTime(0, 0));
  std::map<QDate, std::vector<cppwiki::calendar::CalendarOccurrence>> by_date;
  for (const auto& event : events) {
    if (kind_filter_ == "work" && event.document.kind != document::CalendarEventKind::kWork) {
      continue;
    }
    if (kind_filter_ == "personal" &&
        event.document.kind != document::CalendarEventKind::kPersonal) {
      continue;
    }
    for (auto& occurrence :
         cppwiki::calendar::ExpandOccurrences(event.id, event.document, range_start, range_end)) {
      by_date[occurrence.start.date()].push_back(std::move(occurrence));
    }
  }
  for (auto& [date, occurrences] : by_date) {
    (void)date;
    std::sort(occurrences.begin(), occurrences.end(),
              [](const auto& left, const auto& right) { return left.start < right.start; });
  }

  QJsonArray days;
  for (int index = 0; index < 42; ++index) {
    const auto date = grid_start.addDays(index);
    QJsonArray occurrences;
    const auto found = by_date.find(date);
    if (found != by_date.end()) {
      for (const auto& occurrence : found->second) {
        occurrences.append(OccurrenceToJson(occurrence, clients, colleagues, groups));
      }
    }
    days.append(QJsonObject{
        {QStringLiteral("date"), date.toString(Qt::ISODate)},
        {QStringLiteral("inMonth"), date.month() == current_month_.month()},
        {QStringLiteral("isToday"), date == QDate::currentDate()},
        {QStringLiteral("occurrences"), occurrences},
    });
  }

  QJsonArray clients_json;
  for (const auto& client : clients) {
    QJsonObject item;
    item.insert(QStringLiteral("id"), QStr(client.id));
    item.insert(QStringLiteral("version"), static_cast<qint64>(client.content_version));
    item.insert(QStringLiteral("document"),
                ObjectFromSerialized(document::SerializeClientProfileDocument(client.document)));
    clients_json.append(item);
  }
  QJsonArray colleagues_json;
  for (const auto& colleague : colleagues) {
    QJsonObject item;
    item.insert(QStringLiteral("id"), QStr(colleague.id));
    item.insert(QStringLiteral("version"), static_cast<qint64>(colleague.content_version));
    item.insert(
        QStringLiteral("document"),
        ObjectFromSerialized(document::SerializeColleagueProfileDocument(colleague.document)));
    colleagues_json.append(item);
  }
  QJsonArray groups_json;
  for (const auto& group : groups) {
    QJsonObject item;
    item.insert(QStringLiteral("id"), QStr(group.id));
    item.insert(QStringLiteral("version"), static_cast<qint64>(group.content_version));
    item.insert(QStringLiteral("document"),
                ObjectFromSerialized(document::SerializeColleagueGroupDocument(group.document)));
    groups_json.append(item);
  }

  auto root = OkObject();
  if (!error.empty()) {
    root.insert(QStringLiteral("error"), QStr(error));
  }
  root.insert(QStringLiteral("timezone"), QString::fromUtf8(QTimeZone::systemTimeZoneId()));
  root.insert(QStringLiteral("month"), current_month_.toString(QStringLiteral("yyyy-MM")));
  root.insert(QStringLiteral("monthLabel"), current_month_.toString(QStringLiteral("MMMM yyyy")));
  root.insert(QStringLiteral("today"), QDate::currentDate().toString(Qt::ISODate));
  root.insert(QStringLiteral("selectedDate"), selected_date_.toString(Qt::ISODate));
  root.insert(QStringLiteral("kindFilter"), QStr(kind_filter_));
  root.insert(QStringLiteral("days"), days);
  root.insert(QStringLiteral("clients"), clients_json);
  root.insert(QStringLiteral("colleagues"), colleagues_json);
  root.insert(QStringLiteral("groups"), groups_json);
  root.insert(QStringLiteral("summary"),
              QStringLiteral("%1 event document(s), %2 client(s), %3 colleague(s), %4 group(s)")
                  .arg(events.size())
                  .arg(clients.size())
                  .arg(colleagues.size())
                  .arg(groups.size()));
  return JsonOf(root);
}

auto CalendarWebBridge::setMonth(int year, int month) -> QString {
  if (year < 1 || year > 9999 || month < 1 || month > 12) {
    return JsonOf(ErrorObject("The requested month is invalid."));
  }
  current_month_ = QDate(year, month, 1);
  const auto today = QDate::currentDate();
  selected_date_ =
      (today.year() == current_month_.year() && today.month() == current_month_.month())
          ? today
          : current_month_;
  return getState();
}

auto CalendarWebBridge::selectDate(const QString& date) -> QString {
  const auto parsed = QDate::fromString(date, Qt::ISODate);
  if (!parsed.isValid()) {
    return JsonOf(ErrorObject("The selected date is invalid."));
  }
  selected_date_ = parsed;
  return getState();
}

auto CalendarWebBridge::setKindFilter(const QString& filter) -> QString {
  const auto value = filter.toStdString();
  if (value != "all" && value != "work" && value != "personal") {
    return JsonOf(ErrorObject("The selected event filter is invalid."));
  }
  kind_filter_ = value;
  return getState();
}

auto CalendarWebBridge::goToToday() -> QString {
  selected_date_ = QDate::currentDate();
  current_month_ = QDate(selected_date_.year(), selected_date_.month(), 1);
  return getState();
}

auto CalendarWebBridge::newEvent() -> QString {
  document::CalendarEventDocument event;
  event.kind = document::CalendarEventKind::kWork;
  event.start = cppwiki::calendar::FormatCalendarDateTime(QDateTime(selected_date_, QTime(9, 0)));
  event.end = cppwiki::calendar::FormatCalendarDateTime(QDateTime(selected_date_, QTime(10, 0)));
  event.timezone = SystemTimezone();
  auto root = OkObject();
  root.insert(QStringLiteral("event"),
              ObjectFromSerialized(document::SerializeCalendarEventDocument(event)));
  return JsonOf(root);
}

auto CalendarWebBridge::getEventForEdit(const QString& id, const QString& occurrence_start,
                                        const QString& scope) -> QString {
  const auto parsed_scope = ToScope(scope.toStdString());
  if (!parsed_scope) {
    return JsonOf(ErrorObject("The requested edit scope is invalid."));
  }
  std::string error;
  const auto events = service_->LoadEvents(&error);
  const auto* entry = FindEntry(events, id.toStdString());
  if (entry == nullptr) {
    return JsonOf(
        ErrorObject(error.empty() ? "The selected event is no longer available." : error));
  }
  auto event = entry->document;
  if (*parsed_scope != cppwiki::calendar::EventEditScope::kWholeSeries) {
    const auto start = cppwiki::calendar::ParseCalendarDateTime(occurrence_start.toStdString());
    if (start.isValid()) {
      const auto occurrences =
          cppwiki::calendar::ExpandOccurrences(entry->id, entry->document, start, start.addDays(1));
      for (const auto& occurrence : occurrences) {
        if (occurrence.occurrence_start == occurrence_start.toStdString()) {
          event.start = cppwiki::calendar::FormatCalendarDateTime(occurrence.start);
          event.end = cppwiki::calendar::FormatCalendarDateTime(occurrence.end);
          break;
        }
      }
    }
  }
  auto root = OkObject();
  root.insert(QStringLiteral("event"),
              ObjectFromSerialized(document::SerializeCalendarEventDocument(event)));
  root.insert(QStringLiteral("allowRecurrence"),
              *parsed_scope != cppwiki::calendar::EventEditScope::kThisOccurrence);
  return JsonOf(root);
}

auto CalendarWebBridge::createEvent(const QString& event_json) -> QString {
  document::CalendarEventDocument event;
  std::string error;
  if (!document::ParseCalendarEventDocument(event_json.toStdString(), &event, &error)) {
    return JsonOf(ErrorObject(error));
  }
  const auto id = service_->CreateEvent(event, &error);
  if (!id) {
    return JsonOf(ErrorObject(error));
  }
  auto root = OkObject();
  root.insert(QStringLiteral("id"), QStr(*id));
  return JsonOf(root);
}

auto CalendarWebBridge::updateEvent(const QString& id, const QString& event_json,
                                    const QString& scope, const QString& occurrence_start)
    -> QString {
  document::CalendarEventDocument event;
  std::string error;
  if (!document::ParseCalendarEventDocument(event_json.toStdString(), &event, &error)) {
    return JsonOf(ErrorObject(error));
  }
  const auto parsed_scope = ToScope(scope.toStdString());
  if (!parsed_scope) {
    return JsonOf(ErrorObject("The requested edit scope is invalid."));
  }
  if (!service_->UpdateEvent(id.toStdString(), event, *parsed_scope, occurrence_start.toStdString(),
                             &error)) {
    return JsonOf(ErrorObject(error));
  }
  return JsonOf(OkObject());
}

auto CalendarWebBridge::deleteEvent(const QString& id, const QString& scope,
                                    const QString& occurrence_start) -> QString {
  const auto parsed_scope = ToScope(scope.toStdString());
  if (!parsed_scope) {
    return JsonOf(ErrorObject("The requested edit scope is invalid."));
  }
  std::string error;
  if (!service_->DeleteEvent(id.toStdString(), *parsed_scope, occurrence_start.toStdString(),
                             &error)) {
    return JsonOf(ErrorObject(error));
  }
  return JsonOf(OkObject());
}

auto CalendarWebBridge::createClient(const QString& client_json) -> QString {
  document::ClientProfileDocument client;
  std::string error;
  if (!document::ParseClientProfileDocument(client_json.toStdString(), &client, &error)) {
    return JsonOf(ErrorObject(error));
  }
  const auto id = service_->CreateClient(client, &error);
  if (!id) {
    return JsonOf(ErrorObject(error));
  }
  auto root = OkObject();
  root.insert(QStringLiteral("id"), QStr(*id));
  return JsonOf(root);
}

auto CalendarWebBridge::updateClient(const QString& id, const QString& client_json) -> QString {
  document::ClientProfileDocument client;
  std::string error;
  if (!document::ParseClientProfileDocument(client_json.toStdString(), &client, &error) ||
      !service_->UpdateClient(id.toStdString(), client, &error)) {
    return JsonOf(ErrorObject(error));
  }
  return JsonOf(OkObject());
}

auto CalendarWebBridge::deleteClient(const QString& id) -> QString {
  std::string error;
  if (!service_->DeleteClient(id.toStdString(), &error)) {
    return JsonOf(ErrorObject(error));
  }
  return JsonOf(OkObject());
}

auto CalendarWebBridge::createColleague(const QString& colleague_json) -> QString {
  document::ColleagueProfileDocument colleague;
  std::string error;
  if (!document::ParseColleagueProfileDocument(colleague_json.toStdString(), &colleague, &error)) {
    return JsonOf(ErrorObject(error));
  }
  const auto id = service_->CreateColleague(colleague, &error);
  if (!id) {
    return JsonOf(ErrorObject(error));
  }
  auto root = OkObject();
  root.insert(QStringLiteral("id"), QStr(*id));
  return JsonOf(root);
}

auto CalendarWebBridge::updateColleague(const QString& id, const QString& colleague_json)
    -> QString {
  document::ColleagueProfileDocument colleague;
  std::string error;
  if (!document::ParseColleagueProfileDocument(colleague_json.toStdString(), &colleague, &error) ||
      !service_->UpdateColleague(id.toStdString(), colleague, &error)) {
    return JsonOf(ErrorObject(error));
  }
  return JsonOf(OkObject());
}

auto CalendarWebBridge::deleteColleague(const QString& id) -> QString {
  std::string error;
  if (!service_->DeleteColleague(id.toStdString(), &error)) {
    return JsonOf(ErrorObject(error));
  }
  return JsonOf(OkObject());
}

auto CalendarWebBridge::createGroup(const QString& group_json) -> QString {
  document::ColleagueGroupDocument group;
  std::string error;
  if (!document::ParseColleagueGroupDocument(group_json.toStdString(), &group, &error)) {
    return JsonOf(ErrorObject(error));
  }
  const auto id = service_->CreateGroup(group, &error);
  if (!id) {
    return JsonOf(ErrorObject(error));
  }
  auto root = OkObject();
  root.insert(QStringLiteral("id"), QStr(*id));
  return JsonOf(root);
}

auto CalendarWebBridge::updateGroup(const QString& id, const QString& group_json) -> QString {
  document::ColleagueGroupDocument group;
  std::string error;
  if (!document::ParseColleagueGroupDocument(group_json.toStdString(), &group, &error) ||
      !service_->UpdateGroup(id.toStdString(), group, &error)) {
    return JsonOf(ErrorObject(error));
  }
  return JsonOf(OkObject());
}

auto CalendarWebBridge::deleteGroup(const QString& id) -> QString {
  std::string error;
  if (!service_->DeleteGroup(id.toStdString(), &error)) {
    return JsonOf(ErrorObject(error));
  }
  return JsonOf(OkObject());
}

}  // namespace cppwiki::plugins::calendar
