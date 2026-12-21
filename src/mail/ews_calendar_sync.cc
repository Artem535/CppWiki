#include "mail/ews_calendar_sync.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QString>
#include <QTimeZone>
#include <QUuid>
#include <algorithm>
#include <cstdint>
#include <ews/ews.hpp>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "calendar/calendar_recurrence.h"
#include "calendar/calendar_service.h"
#include "document/calendar_entities_schema.h"

namespace cppwiki::mail {
namespace {

struct LocalItemState {
  std::string local_id;
  std::int64_t local_content_version = 0;
};

struct CalendarSyncState {
  std::string sync_state;
  std::map<std::string, LocalItemState> items;
};

auto QStr(std::string_view value) -> QString {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

auto Now() -> std::string {
  return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString();
}

auto Lowercase(std::string value) -> std::string {
  std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
    return static_cast<char>(std::tolower(character));
  });
  return value;
}

auto SanitizeError(std::string message, const std::string& password) -> std::string {
  if (!password.empty()) {
    std::string::size_type position = 0;
    while ((position = message.find(password, position)) != std::string::npos) {
      message.replace(position, password.size(), "***");
      position += 3;
    }
  }
  constexpr std::size_t kMaxErrorLength = 500;
  if (message.size() > kMaxErrorLength) {
    message.resize(kMaxErrorLength);
    message += "...";
  }
  return message;
}

void EnsureEwsInitialized() {
  static std::once_flag once;
  std::call_once(once, [] { ews::set_up(); });
}

auto MakeService(const EwsConfig& config) -> std::unique_ptr<ews::service> {
  EnsureEwsInitialized();
  std::unique_ptr<ews::service> service;
  if (config.auth == "basic") {
    service = std::make_unique<ews::service>(
        config.url, ews::basic_credentials(EwsBasicLoginName(config), config.password));
  } else {
    service =
        std::make_unique<ews::service>(config.url, config.domain, config.username, config.password);
  }
  service->set_timeout(std::chrono::seconds(60));
  return service;
}

auto ParseState(const std::filesystem::path& path, CalendarSyncState* state, std::string* error)
    -> bool {
  if (path.empty()) {
    if (error != nullptr) {
      *error = "The Exchange calendar sync state path is not available.";
    }
    return false;
  }
  if (!std::filesystem::exists(path)) {
    *state = CalendarSyncState{};
    return true;
  }
  QFile file(QStr(path.string()));
  if (!file.open(QIODevice::ReadOnly)) {
    if (error != nullptr) {
      *error = "Could not read the Exchange calendar sync state.";
    }
    return false;
  }
  const auto document = QJsonDocument::fromJson(file.readAll());
  if (!document.isObject() ||
      document.object().value(QStringLiteral("schema_version")).toInt() != 1) {
    if (error != nullptr) {
      *error = "The Exchange calendar sync state is invalid.";
    }
    return false;
  }
  const auto root = document.object();
  state->sync_state = root.value(QStringLiteral("sync_state")).toString().toStdString();
  state->items.clear();
  const auto items = root.value(QStringLiteral("items"));
  if (!items.isUndefined() && !items.isObject()) {
    if (error != nullptr) {
      *error = "The Exchange calendar sync state is invalid.";
    }
    return false;
  }
  const auto items_object = items.toObject();
  for (auto it = items_object.begin(); it != items_object.end(); ++it) {
    const auto value = it.value().toObject();
    LocalItemState item;
    item.local_id = value.value(QStringLiteral("local_id")).toString().toStdString();
    item.local_content_version = value.value(QStringLiteral("local_content_version")).toInteger();
    if (item.local_id.empty()) {
      if (error != nullptr) {
        *error = "The Exchange calendar sync state contains an item without a local id.";
      }
      return false;
    }
    state->items.emplace(it.key().toStdString(), std::move(item));
  }
  return true;
}

auto WriteState(const std::filesystem::path& path, const CalendarSyncState& state,
                std::string* error) -> bool {
  std::error_code filesystem_error;
  std::filesystem::create_directories(path.parent_path(), filesystem_error);
  QSaveFile file(QStr(path.string()));
  if (!file.open(QIODevice::WriteOnly)) {
    if (error != nullptr) {
      *error = "Could not write the Exchange calendar sync state.";
    }
    return false;
  }
  QJsonObject items;
  for (const auto& [ews_id, item] : state.items) {
    items.insert(QStr(ews_id), QJsonObject{
                                   {QStringLiteral("local_id"), QStr(item.local_id)},
                                   {QStringLiteral("local_content_version"),
                                    static_cast<qint64>(item.local_content_version)},
                               });
  }
  const QJsonObject root{
      {QStringLiteral("schema_version"), 1},
      {QStringLiteral("sync_state"), QStr(state.sync_state)},
      {QStringLiteral("items"), items},
  };
  file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
  if (!file.commit()) {
    if (error != nullptr) {
      *error = "Could not save the Exchange calendar sync state.";
    }
    return false;
  }
  return true;
}

auto LocalIdForEwsItem(const std::string& ews_id) -> std::string {
  const auto hash =
      QCryptographicHash::hash(QByteArray::fromStdString(ews_id), QCryptographicHash::Sha256)
          .toHex()
          .left(32)
          .toStdString();
  return "ews-" + hash;
}

auto ParseEwsDateTime(const std::string& text, const QTimeZone& timezone) -> QDateTime {
  auto parsed = QDateTime::fromString(QStr(text), Qt::ISODateWithMs);
  if (!parsed.isValid()) {
    parsed = QDateTime::fromString(QStr(text), Qt::ISODate);
  }
  if (!parsed.isValid()) {
    return {};
  }
  if (parsed.timeSpec() == Qt::LocalTime) {
    return parsed;
  }
  return parsed.toTimeZone(timezone);
}

auto FormatForCppWikiLocal(const QDateTime& value) -> std::string {
  return value.toString(QStringLiteral("yyyy-MM-ddTHH:mm:ss")).toStdString();
}

auto ParseEwsDate(const std::string& text) -> std::string {
  auto parsed = QDateTime::fromString(QStr(text), Qt::ISODateWithMs);
  if (!parsed.isValid()) {
    parsed = QDateTime::fromString(QStr(text), Qt::ISODate);
  }
  if (!parsed.isValid()) {
    return {};
  }
  return parsed.date().toString(Qt::ISODate).toStdString();
}

auto EwsWeekdayToIso(ews::day_of_week weekday) -> std::optional<int> {
  switch (weekday) {
    case ews::day_of_week::sun:
      return 7;
    case ews::day_of_week::mon:
      return 1;
    case ews::day_of_week::tue:
      return 2;
    case ews::day_of_week::wed:
      return 3;
    case ews::day_of_week::thu:
      return 4;
    case ews::day_of_week::fri:
      return 5;
    case ews::day_of_week::sat:
      return 6;
  }
  return std::nullopt;
}

auto ComputeUntilForCount(const document::CalendarEventDocument& event, int count,
                          std::string* until) -> bool {
  if (count <= 0) {
    return false;
  }
  auto probe = event;
  probe.recurrence.until.clear();
  const auto start = calendar::ParseCalendarDateTime(probe.start);
  if (!start.isValid()) {
    return false;
  }
  const auto occurrences = calendar::ExpandOccurrences("", probe, start, start.addYears(50));
  if (static_cast<int>(occurrences.size()) < count) {
    return false;
  }
  *until = occurrences[static_cast<std::size_t>(count - 1)]
               .start.date()
               .toString(Qt::ISODate)
               .toStdString();
  return true;
}

auto MapRecurrence(const ews::calendar_item& item, document::CalendarEventDocument* event,
                   const QTimeZone& timezone) -> bool {
  auto [pattern, range] = item.get_recurrence();
  if (!pattern) {
    return true;
  }
  auto* recurrence = &event->recurrence;
  if (auto* daily = dynamic_cast<ews::daily_recurrence*>(pattern.get())) {
    recurrence->frequency = document::CalendarRecurrenceFrequency::kDaily;
    recurrence->interval = static_cast<int>(std::max<std::uint32_t>(1, daily->get_interval()));
  } else if (auto* weekly = dynamic_cast<ews::weekly_recurrence*>(pattern.get())) {
    recurrence->frequency = document::CalendarRecurrenceFrequency::kWeekly;
    recurrence->interval = static_cast<int>(std::max<std::uint32_t>(1, weekly->get_interval()));
    for (const auto weekday : weekly->get_days_of_week()) {
      const auto iso = EwsWeekdayToIso(weekday);
      if (!iso) {
        return false;
      }
      recurrence->weekdays.push_back(*iso);
    }
    std::sort(recurrence->weekdays.begin(), recurrence->weekdays.end());
    recurrence->weekdays.erase(
        std::unique(recurrence->weekdays.begin(), recurrence->weekdays.end()),
        recurrence->weekdays.end());
  } else if (auto* monthly = dynamic_cast<ews::absolute_monthly_recurrence*>(pattern.get())) {
    recurrence->frequency = document::CalendarRecurrenceFrequency::kMonthly;
    recurrence->interval = static_cast<int>(std::max<std::uint32_t>(1, monthly->get_interval()));
  } else if (auto* yearly = dynamic_cast<ews::absolute_yearly_recurrence*>(pattern.get())) {
    (void)yearly;
    recurrence->frequency = document::CalendarRecurrenceFrequency::kYearly;
    recurrence->interval = 1;
  } else {
    // Relative monthly/yearly patterns need BYSETPOS-style expansion that the local recurrence
    // model does not represent yet; skip rather than silently producing wrong dates.
    return false;
  }

  if (range) {
    if (dynamic_cast<ews::no_end_recurrence_range*>(range.get()) != nullptr) {
      recurrence->until.clear();
    } else if (auto* end_date = dynamic_cast<ews::end_date_recurrence_range*>(range.get())) {
      recurrence->until = ParseEwsDate(end_date->get_end_date().to_string());
      if (recurrence->until.empty()) {
        return false;
      }
    } else if (auto* numbered = dynamic_cast<ews::numbered_recurrence_range*>(range.get())) {
      if (!ComputeUntilForCount(*event, static_cast<int>(numbered->get_number_of_occurrences()),
                                &recurrence->until)) {
        return false;
      }
    } else {
      return false;
    }
  }

  for (const auto& occurrence : item.get_deleted_occurrences()) {
    const auto start = ParseEwsDateTime(occurrence.get_original_start().to_string(), timezone);
    if (start.isValid()) {
      recurrence->exclusions.push_back(FormatForCppWikiLocal(start));
    }
  }
  return true;
}

struct ContactRef {
  document::CalendarParticipantType type = document::CalendarParticipantType::kClient;
  std::string id;
};

auto MapParticipants(const ews::calendar_item& item,
                     const std::map<std::string, ContactRef>& by_email,
                     document::CalendarEventDocument* event) -> void {
  std::set<std::pair<int, std::string>> seen;
  const auto add = [&](const std::vector<ews::attendee>& attendees) {
    for (const auto& attendee : attendees) {
      const auto email = Lowercase(attendee.get_mailbox().value());
      const auto found = by_email.find(email);
      if (found == by_email.end()) {
        continue;
      }
      if (seen.emplace(static_cast<int>(found->second.type), found->second.id).second) {
        event->participants.push_back(document::CalendarParticipant{
            .type = found->second.type,
            .id = found->second.id,
        });
      }
    }
  };
  add(item.get_required_attendees());
  add(item.get_optional_attendees());
}

auto BuildLocalEvent(const ews::calendar_item& item,
                     const std::map<std::string, ContactRef>& by_email, const QTimeZone& timezone,
                     document::CalendarEventDocument* event) -> bool {
  const auto start = ParseEwsDateTime(item.get_start().to_string(), timezone);
  const auto end = ParseEwsDateTime(item.get_end().to_string(), timezone);
  if (!start.isValid() || !end.isValid() || !(start < end)) {
    return false;
  }
  event->title = item.get_subject().empty() ? std::string("Exchange event") : item.get_subject();
  event->description = item.get_body().content();
  event->kind = item.get_sensitivity() == ews::sensitivity::normal
                    ? document::CalendarEventKind::kWork
                    : document::CalendarEventKind::kPersonal;
  event->start = FormatForCppWikiLocal(start);
  event->end = FormatForCppWikiLocal(end);
  event->timezone = timezone.id().toStdString();
  event->all_day = item.is_all_day_event();
  MapParticipants(item, by_email, event);
  return MapRecurrence(item, event, timezone);
}

auto ReadEventSnapshots(plugins::IDocumentAccess& documents, const std::string& workspace_id,
                        std::map<std::string, std::int64_t>* versions) -> void {
  for (const auto& entry : documents.ListDocuments()) {
    if (entry.kind == document::DocumentKind::kCalendarEvent.key() &&
        entry.workspace_id == workspace_id) {
      versions->emplace(entry.id, entry.content_version);
    }
  }
}

auto BuildContactMap(plugins::IDocumentAccess& documents, const std::string& workspace_id,
                     std::map<std::string, ContactRef>* by_email) -> void {
  calendar::CalendarService service(documents, workspace_id);
  std::string error;
  for (const auto& client : service.LoadClients(&error)) {
    const auto email = Lowercase(client.document.email);
    if (!email.empty()) {
      by_email->try_emplace(email, ContactRef{
                                       .type = document::CalendarParticipantType::kClient,
                                       .id = client.id,
                                   });
    }
  }
  for (const auto& colleague : service.LoadColleagues(&error)) {
    const auto email = Lowercase(colleague.document.email);
    if (!email.empty()) {
      by_email->try_emplace(email, ContactRef{
                                       .type = document::CalendarParticipantType::kColleague,
                                       .id = colleague.id,
                                   });
    }
  }
}

auto SyncFolderChanges(ews::service& service, std::string* sync_state,
                       std::vector<ews::item_id>* created, std::vector<ews::item_id>* updated,
                       std::vector<ews::item_id>* deleted) -> void {
  const ews::distinguished_folder_id calendar(ews::standard_folder::calendar);
  for (int page = 0; page < 1000; ++page) {
    const auto result = service.sync_folder_items(calendar, *sync_state, 512);
    created->insert(created->end(), result.get_created_items().begin(),
                    result.get_created_items().end());
    updated->insert(updated->end(), result.get_updated_items().begin(),
                    result.get_updated_items().end());
    deleted->insert(deleted->end(), result.get_deleted_items().begin(),
                    result.get_deleted_items().end());
    *sync_state = result.get_sync_state();
    if (result.get_includes_last_item_in_range()) {
      return;
    }
  }
  throw std::runtime_error("Exchange calendar sync exceeded the page limit.");
}

auto SaveLocalEvent(plugins::IDocumentAccess& documents, const std::string& workspace_id,
                    const std::string& local_id, const document::CalendarEventDocument& event,
                    std::optional<std::int64_t> expected_version, const std::string& author,
                    std::string* error) -> bool {
  plugins::DocumentWrite write;
  write.id = local_id;
  write.kind = std::string(document::DocumentKind::kCalendarEvent.key());
  write.title = event.title;
  write.workspace_id = workspace_id;
  write.body = document::SerializeCalendarEventDocument(event).toStdString();
  write.expected_content_version = expected_version;
  write.updated_by = author;
  if (!documents.Save(write)) {
    if (error != nullptr) {
      *error = "Could not save an imported Exchange calendar event.";
    }
    return false;
  }
  return true;
}

}  // namespace

auto SyncEwsCalendar(const EwsCalendarSyncConfig& config, plugins::IDocumentAccess& documents,
                     std::string* error) -> std::optional<EwsCalendarSyncResult> {
  if (error != nullptr) {
    error->clear();
  }
  if (!ValidateEwsConfig(config.ews, error)) {
    return std::nullopt;
  }
  if (config.state_path.empty()) {
    if (error != nullptr) {
      *error = "The Exchange calendar sync state path is not available.";
    }
    return std::nullopt;
  }

  CalendarSyncState state;
  if (!ParseState(config.state_path, &state, error)) {
    return std::nullopt;
  }
  std::map<std::string, std::int64_t> local_versions;
  ReadEventSnapshots(documents, config.workspace_id, &local_versions);
  std::map<std::string, ContactRef> by_email;
  BuildContactMap(documents, config.workspace_id, &by_email);

  const auto timezone = QTimeZone::systemTimeZone();
  const auto author = std::string("cppwiki.mail.ews");
  try {
    const auto service = MakeService(config.ews);
    std::vector<ews::item_id> created;
    std::vector<ews::item_id> updated;
    std::vector<ews::item_id> deleted;
    auto next_sync_state = state.sync_state;
    SyncFolderChanges(*service, &next_sync_state, &created, &updated, &deleted);

    EwsCalendarSyncResult result;

    // Remote deletions first: mapping is keyed by Exchange item id. Deletion is always a soft
    // delete so local content remains recoverable in trash.
    for (const auto& id : deleted) {
      const auto found = state.items.find(id.id());
      if (found == state.items.end()) {
        continue;
      }
      if (local_versions.contains(found->second.local_id)) {
        if (!documents.Trash(std::string(document::DocumentKind::kCalendarEvent.key()),
                             found->second.local_id)) {
          if (error != nullptr) {
            *error = "Could not move a removed Exchange event to trash.";
          }
          return std::nullopt;
        }
        ++result.removed;
      }
      state.items.erase(found);
    }

    std::map<std::string, ews::item_id> changed;
    for (const auto& id : created) {
      changed.emplace(id.id(), id);
    }
    for (const auto& id : updated) {
      changed.emplace(id.id(), id);
    }
    std::vector<ews::item_id> ids;
    ids.reserve(changed.size());
    for (const auto& [id, item_id] : changed) {
      (void)id;
      ids.push_back(item_id);
    }

    constexpr std::size_t kFetchBatchSize = 64;
    for (std::size_t offset = 0; offset < ids.size(); offset += kFetchBatchSize) {
      std::vector<ews::item_id> batch;
      const auto end = std::min(ids.size(), offset + kFetchBatchSize);
      for (std::size_t index = offset; index < end; ++index) {
        batch.push_back(ids[index]);
      }
      ews::item_shape shape(ews::base_shape::all_properties);
      shape.set_body_type(ews::body_type::plain_text);
      const auto items = service->get_calendar_items(batch, shape);
      for (const auto& item : items) {
        const auto ews_id = item.get_item_id().id();
        const auto type = item.get_calendar_item_type();
        if (item.is_cancelled() || type == ews::calendar_item_type::occurrence ||
            type == ews::calendar_item_type::exception) {
          ++result.skipped;
          continue;
        }
        document::CalendarEventDocument event;
        if (!BuildLocalEvent(item, by_email, timezone, &event)) {
          ++result.skipped;
          continue;
        }
        const auto state_it = state.items.find(ews_id);
        const auto local_id =
            state_it == state.items.end() ? LocalIdForEwsItem(ews_id) : state_it->second.local_id;
        const auto local_it = local_versions.find(local_id);
        if (local_it == local_versions.end()) {
          if (state_it != state.items.end()) {
            // A locally deleted/trashed imported event is respected while the remote item stays.
            ++result.skipped;
            continue;
          }
          if (!SaveLocalEvent(documents, config.workspace_id, local_id, event, std::nullopt, author,
                              error)) {
            return std::nullopt;
          }
          state.items[ews_id] = LocalItemState{.local_id = local_id, .local_content_version = 1};
          ++result.imported;
          continue;
        }
        if (state_it == state.items.end()) {
          ++result.conflicts;
          continue;
        }
        if (local_it->second != state_it->second.local_content_version) {
          ++result.conflicts;
          continue;
        }
        if (!SaveLocalEvent(documents, config.workspace_id, local_id, event, local_it->second,
                            author, error)) {
          return std::nullopt;
        }
        state_it->second.local_content_version = local_it->second + 1;
        ++result.updated;
      }
    }

    state.sync_state = std::move(next_sync_state);
    if (!WriteState(config.state_path, state, error)) {
      return std::nullopt;
    }
    return result;
  } catch (const std::exception& exception) {
    if (error != nullptr) {
      *error = "EWS calendar sync failed: " + SanitizeError(exception.what(), config.ews.password);
    }
    return std::nullopt;
  }
}

}  // namespace cppwiki::mail
