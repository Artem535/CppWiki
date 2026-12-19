#include "document/calendar_entities_schema.h"

#include <QDate>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <algorithm>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cppwiki::document {
namespace {

auto QStr(std::string_view value) -> QString {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

auto ParseRoot(std::string_view snapshot_json, QJsonObject* root, std::string* error) -> bool {
  QJsonParseError parse_error{};
  const auto parsed = QJsonDocument::fromJson(
      QByteArray(snapshot_json.data(), static_cast<qsizetype>(snapshot_json.size())), &parse_error);
  if (parse_error.error != QJsonParseError::NoError || !parsed.isObject()) {
    *error = "A calendar snapshot must be a JSON object.";
    return false;
  }
  *root = parsed.object();
  if (root->value(QStringLiteral("schema_version")).toInteger() != 1) {
    *error = "A calendar snapshot must have schema_version 1.";
    return false;
  }
  return true;
}

auto ReadString(const QJsonObject& root, const char* key, std::string* out, std::string* error,
                bool required) -> bool {
  const auto value = root.value(QString::fromLatin1(key));
  if (value.isUndefined() || value.isNull()) {
    if (required) {
      *error = std::string("Missing string field '") + key + "'.";
      return false;
    }
    out->clear();
    return true;
  }
  if (!value.isString()) {
    *error = std::string("Field '") + key + "' must be a string.";
    return false;
  }
  *out = value.toString().toStdString();
  return true;
}

auto ReadBool(const QJsonObject& root, const char* key, bool* out, std::string* error,
              bool required) -> bool {
  const auto value = root.value(QString::fromLatin1(key));
  if (value.isUndefined() || value.isNull()) {
    if (required) {
      *error = std::string("Missing boolean field '") + key + "'.";
      return false;
    }
    return true;
  }
  if (!value.isBool()) {
    *error = std::string("Field '") + key + "' must be a boolean.";
    return false;
  }
  *out = value.toBool();
  return true;
}

auto IsValidDateTime(std::string_view value) -> bool {
  return QDateTime::fromString(QStr(value), Qt::ISODate).isValid();
}

auto IsValidDate(std::string_view value) -> bool {
  return QDate::fromString(QStr(value), Qt::ISODate).isValid();
}

auto ReadStringArray(const QJsonObject& root, const char* key, std::vector<std::string>* out,
                     std::string* error) -> bool {
  const auto value = root.value(QString::fromLatin1(key));
  if (value.isUndefined() || value.isNull()) {
    out->clear();
    return true;
  }
  if (!value.isArray()) {
    *error = std::string("Field '") + key + "' must be an array of strings.";
    return false;
  }
  out->clear();
  for (const auto& item : value.toArray()) {
    if (!item.isString()) {
      *error = std::string("Field '") + key + "' must contain only strings.";
      return false;
    }
    out->push_back(item.toString().toStdString());
  }
  return true;
}

auto ParseEvent(std::string_view snapshot_json, CalendarEventDocument* document, std::string* error)
    -> bool {
  QJsonObject root;
  if (!ParseRoot(snapshot_json, &root, error)) {
    return false;
  }
  CalendarEventDocument parsed;
  if (!ReadString(root, "title", &parsed.title, error, true) ||
      !ReadString(root, "description", &parsed.description, error, false) ||
      !ReadString(root, "start", &parsed.start, error, true) ||
      !ReadString(root, "end", &parsed.end, error, true) ||
      !ReadString(root, "timezone", &parsed.timezone, error, false) ||
      !ReadBool(root, "all_day", &parsed.all_day, error, false)) {
    return false;
  }
  std::string kind;
  if (!ReadString(root, "kind", &kind, error, true)) {
    return false;
  }
  const auto parsed_kind = CalendarEventKindFromString(kind);
  if (!parsed_kind.has_value()) {
    *error = "Calendar event kind must be 'work' or 'personal'.";
    return false;
  }
  parsed.kind = *parsed_kind;
  if (parsed.title.empty()) {
    *error = "A calendar event must have a non-empty title.";
    return false;
  }

  const auto recurrence_value = root.value(QStringLiteral("recurrence"));
  if (!recurrence_value.isUndefined() && !recurrence_value.isNull()) {
    if (!recurrence_value.isObject()) {
      *error = "Calendar event recurrence must be an object.";
      return false;
    }
    const auto recurrence = recurrence_value.toObject();
    std::string frequency;
    if (!ReadString(recurrence, "frequency", &frequency, error, true)) {
      return false;
    }
    const auto parsed_frequency = CalendarRecurrenceFrequencyFromString(frequency);
    if (!parsed_frequency.has_value()) {
      *error = "Unknown calendar recurrence frequency.";
      return false;
    }
    parsed.recurrence.frequency = *parsed_frequency;
    const auto interval = recurrence.value(QStringLiteral("interval"));
    if (!interval.isUndefined()) {
      if (!interval.isDouble() || interval.toInteger() < 1) {
        *error = "Calendar recurrence interval must be a positive integer.";
        return false;
      }
      parsed.recurrence.interval = static_cast<int>(interval.toInteger());
    }
    const auto weekdays = recurrence.value(QStringLiteral("weekdays"));
    if (!weekdays.isUndefined() && !weekdays.isNull()) {
      if (!weekdays.isArray()) {
        *error = "Calendar recurrence weekdays must be an array.";
        return false;
      }
      for (const auto& weekday : weekdays.toArray()) {
        if (!weekday.isDouble()) {
          *error = "Calendar recurrence weekdays must be integers.";
          return false;
        }
        const auto day = weekday.toInteger();
        if (day < 1 || day > 7) {
          *error = "Calendar recurrence weekday must be between 1 and 7.";
          return false;
        }
        parsed.recurrence.weekdays.push_back(static_cast<int>(day));
      }
    }
    if (!ReadString(recurrence, "until", &parsed.recurrence.until, error, false) ||
        !ReadStringArray(recurrence, "exclusions", &parsed.recurrence.exclusions, error)) {
      return false;
    }
  }

  if (!IsValidDateTime(parsed.start) || !IsValidDateTime(parsed.end)) {
    *error = "Calendar event start and end must be ISO date-times.";
    return false;
  }
  if (!(QDateTime::fromString(QStr(parsed.start), Qt::ISODate) <
        QDateTime::fromString(QStr(parsed.end), Qt::ISODate))) {
    *error = "Calendar event end must be after start.";
    return false;
  }
  if (!parsed.recurrence.until.empty() && !IsValidDate(parsed.recurrence.until)) {
    *error = "Calendar recurrence until must be a yyyy-MM-dd date.";
    return false;
  }
  if (!parsed.recurrence.until.empty() &&
      QDate::fromString(QStr(parsed.recurrence.until), Qt::ISODate) <
          QDateTime::fromString(QStr(parsed.start), Qt::ISODate).date()) {
    *error = "Calendar recurrence until must not be before the event start.";
    return false;
  }
  for (const auto& exclusion : parsed.recurrence.exclusions) {
    if (!IsValidDateTime(exclusion)) {
      *error = "Calendar recurrence exclusions must be ISO date-times.";
      return false;
    }
  }

  const auto participants_value = root.value(QStringLiteral("participants"));
  if (!participants_value.isUndefined() && !participants_value.isNull()) {
    if (!participants_value.isArray()) {
      *error = "Calendar event participants must be an array.";
      return false;
    }
    for (const auto& value : participants_value.toArray()) {
      if (!value.isObject()) {
        *error = "Calendar event participants must be objects.";
        return false;
      }
      const auto object = value.toObject();
      CalendarParticipant participant;
      std::string type;
      if (!ReadString(object, "type", &type, error, true) ||
          !ReadString(object, "id", &participant.id, error, true)) {
        return false;
      }
      const auto parsed_type = CalendarParticipantTypeFromString(type);
      if (!parsed_type.has_value() || participant.id.empty()) {
        *error = "Calendar event participant type/id is invalid.";
        return false;
      }
      participant.type = *parsed_type;
      parsed.participants.push_back(std::move(participant));
    }
  }
  if (document != nullptr) {
    *document = std::move(parsed);
  }
  return true;
}

auto ParseClient(std::string_view snapshot_json, ClientProfileDocument* document,
                 std::string* error) -> bool {
  QJsonObject root;
  if (!ParseRoot(snapshot_json, &root, error)) {
    return false;
  }
  ClientProfileDocument parsed;
  if (!ReadString(root, "name", &parsed.name, error, true) ||
      !ReadString(root, "email", &parsed.email, error, false) ||
      !ReadString(root, "phone", &parsed.phone, error, false) ||
      !ReadString(root, "city", &parsed.city, error, false) ||
      !ReadString(root, "country", &parsed.country, error, false) ||
      !ReadString(root, "timezone", &parsed.timezone, error, false) ||
      !ReadString(root, "birthday", &parsed.birthday, error, false) ||
      !ReadString(root, "notes", &parsed.notes, error, false) ||
      !ReadBool(root, "active", &parsed.active, error, false)) {
    return false;
  }
  if (parsed.name.empty()) {
    *error = "A client profile must have a non-empty name.";
    return false;
  }
  if (!parsed.birthday.empty() && !IsValidDate(parsed.birthday)) {
    *error = "A client birthday must be a yyyy-MM-dd date.";
    return false;
  }
  if (document != nullptr) {
    *document = std::move(parsed);
  }
  return true;
}

auto ParseColleague(std::string_view snapshot_json, ColleagueProfileDocument* document,
                    std::string* error) -> bool {
  QJsonObject root;
  if (!ParseRoot(snapshot_json, &root, error)) {
    return false;
  }
  ColleagueProfileDocument parsed;
  if (!ReadString(root, "name", &parsed.name, error, true) ||
      !ReadString(root, "email", &parsed.email, error, false) ||
      !ReadString(root, "phone", &parsed.phone, error, false) ||
      !ReadString(root, "notes", &parsed.notes, error, false)) {
    return false;
  }
  if (parsed.name.empty()) {
    *error = "A colleague profile must have a non-empty name.";
    return false;
  }
  if (document != nullptr) {
    *document = std::move(parsed);
  }
  return true;
}

auto ParseGroup(std::string_view snapshot_json, ColleagueGroupDocument* document,
                std::string* error) -> bool {
  QJsonObject root;
  if (!ParseRoot(snapshot_json, &root, error)) {
    return false;
  }
  ColleagueGroupDocument parsed;
  if (!ReadString(root, "name", &parsed.name, error, true) ||
      !ReadStringArray(root, "member_ids", &parsed.member_ids, error)) {
    return false;
  }
  if (parsed.name.empty()) {
    *error = "A colleague group must have a non-empty name.";
    return false;
  }
  std::set<std::string> members;
  for (const auto& member : parsed.member_ids) {
    if (member.empty() || !members.insert(member).second) {
      *error = "A colleague group must have unique, non-empty member ids.";
      return false;
    }
  }
  if (document != nullptr) {
    *document = std::move(parsed);
  }
  return true;
}

template <typename Parser>
auto ValidateWithParser(const QByteArray& snapshot_json, Parser parser)
    -> DocumentValidator::Result {
  DocumentValidator::Result result;
  result.raw_snapshot_json =
      std::string(snapshot_json.constData(), static_cast<std::size_t>(snapshot_json.size()));
  std::string error;
  if (!parser(std::string_view(result.raw_snapshot_json), nullptr, &error)) {
    QJsonParseError parse_error{};
    const auto document = QJsonDocument::fromJson(snapshot_json, &parse_error);
    ValidationErrorCode code = ValidationErrorCode::kInvalidCalendarDocument;
    if (parse_error.error != QJsonParseError::NoError) {
      code = ValidationErrorCode::kInvalidJson;
    } else if (!document.isObject()) {
      code = ValidationErrorCode::kInvalidRoot;
    }
    result.error = ValidationError{.code = code, .message = std::move(error)};
  }
  return result;
}

auto JsonStringArray(const std::vector<std::string>& values) -> QJsonArray {
  QJsonArray array;
  for (const auto& value : values) {
    array.append(QStr(value));
  }
  return array;
}

auto JsonString(const std::string& value) -> QJsonValue {
  return QJsonValue(QStr(value));
}

}  // namespace

auto ToString(CalendarEventKind kind) -> std::string_view {
  switch (kind) {
    case CalendarEventKind::kWork:
      return "work";
    case CalendarEventKind::kPersonal:
      return "personal";
  }
  return "work";
}

auto ToString(CalendarRecurrenceFrequency frequency) -> std::string_view {
  switch (frequency) {
    case CalendarRecurrenceFrequency::kNone:
      return "none";
    case CalendarRecurrenceFrequency::kDaily:
      return "daily";
    case CalendarRecurrenceFrequency::kWeekly:
      return "weekly";
    case CalendarRecurrenceFrequency::kMonthly:
      return "monthly";
    case CalendarRecurrenceFrequency::kYearly:
      return "yearly";
  }
  return "none";
}

auto ToString(CalendarParticipantType type) -> std::string_view {
  switch (type) {
    case CalendarParticipantType::kClient:
      return "client";
    case CalendarParticipantType::kColleague:
      return "colleague";
    case CalendarParticipantType::kGroup:
      return "group";
  }
  return "client";
}

auto CalendarEventKindFromString(std::string_view value) -> std::optional<CalendarEventKind> {
  if (value == "work") {
    return CalendarEventKind::kWork;
  }
  if (value == "personal") {
    return CalendarEventKind::kPersonal;
  }
  return std::nullopt;
}

auto CalendarRecurrenceFrequencyFromString(std::string_view value)
    -> std::optional<CalendarRecurrenceFrequency> {
  if (value == "none") {
    return CalendarRecurrenceFrequency::kNone;
  }
  if (value == "daily") {
    return CalendarRecurrenceFrequency::kDaily;
  }
  if (value == "weekly") {
    return CalendarRecurrenceFrequency::kWeekly;
  }
  if (value == "monthly") {
    return CalendarRecurrenceFrequency::kMonthly;
  }
  if (value == "yearly") {
    return CalendarRecurrenceFrequency::kYearly;
  }
  return std::nullopt;
}

auto CalendarParticipantTypeFromString(std::string_view value)
    -> std::optional<CalendarParticipantType> {
  if (value == "client") {
    return CalendarParticipantType::kClient;
  }
  if (value == "colleague") {
    return CalendarParticipantType::kColleague;
  }
  if (value == "group") {
    return CalendarParticipantType::kGroup;
  }
  return std::nullopt;
}

auto SerializeCalendarEventDocument(const CalendarEventDocument& document) -> QByteArray {
  QJsonObject recurrence;
  recurrence.insert(QStringLiteral("frequency"), QStr(ToString(document.recurrence.frequency)));
  recurrence.insert(QStringLiteral("interval"), document.recurrence.interval);
  QJsonArray weekdays;
  for (const auto day : document.recurrence.weekdays) {
    weekdays.append(day);
  }
  recurrence.insert(QStringLiteral("weekdays"), weekdays);
  recurrence.insert(QStringLiteral("until"), QStr(document.recurrence.until));
  recurrence.insert(QStringLiteral("exclusions"), JsonStringArray(document.recurrence.exclusions));

  QJsonArray participants;
  for (const auto& participant : document.participants) {
    participants.append(QJsonObject{
        {QStringLiteral("type"), QStr(ToString(participant.type))},
        {QStringLiteral("id"), QStr(participant.id)},
    });
  }

  QJsonObject root;
  root.insert(QStringLiteral("schema_version"), 1);
  root.insert(QStringLiteral("title"), QStr(document.title));
  root.insert(QStringLiteral("description"), QStr(document.description));
  root.insert(QStringLiteral("kind"), QStr(ToString(document.kind)));
  root.insert(QStringLiteral("start"), QStr(document.start));
  root.insert(QStringLiteral("end"), QStr(document.end));
  root.insert(QStringLiteral("timezone"), QStr(document.timezone));
  root.insert(QStringLiteral("all_day"), document.all_day);
  root.insert(QStringLiteral("recurrence"), recurrence);
  root.insert(QStringLiteral("participants"), participants);
  return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

auto ParseCalendarEventDocument(std::string_view snapshot_json, CalendarEventDocument* document,
                                std::string* error) -> bool {
  std::string local_error;
  auto parsed = CalendarEventDocument{};
  const auto ok = ParseEvent(snapshot_json, &parsed, &local_error);
  if (!ok) {
    if (error != nullptr) {
      *error = local_error;
    }
    return false;
  }
  if (document != nullptr) {
    *document = std::move(parsed);
  }
  return true;
}

auto ValidateCalendarEventSnapshotJson(const QByteArray& snapshot_json)
    -> DocumentValidator::Result {
  return ValidateWithParser(snapshot_json, ParseEvent);
}

auto MakeEmptyCalendarEventSnapshot(std::string_view document_id, std::string_view title)
    -> QByteArray {
  (void)document_id;
  CalendarEventDocument document;
  document.title = title.empty() ? std::string("Calendar event") : std::string(title);
  document.start = "2000-01-01T09:00:00";
  document.end = "2000-01-01T10:00:00";
  document.timezone = "UTC";
  return SerializeCalendarEventDocument(document);
}

auto CalendarEventPlainTextFromSnapshot(const QByteArray& snapshot_json) -> std::string {
  CalendarEventDocument document;
  if (!ParseCalendarEventDocument(std::string_view(snapshot_json.constData(),
                                                   static_cast<std::size_t>(snapshot_json.size())),
                                  &document, nullptr)) {
    return {};
  }
  return document.description;
}

auto SerializeClientProfileDocument(const ClientProfileDocument& document) -> QByteArray {
  QJsonObject root{
      {QStringLiteral("schema_version"), 1},
      {QStringLiteral("name"), QStr(document.name)},
      {QStringLiteral("email"), QStr(document.email)},
      {QStringLiteral("phone"), QStr(document.phone)},
      {QStringLiteral("city"), QStr(document.city)},
      {QStringLiteral("country"), QStr(document.country)},
      {QStringLiteral("timezone"), QStr(document.timezone)},
      {QStringLiteral("birthday"), QStr(document.birthday)},
      {QStringLiteral("notes"), QStr(document.notes)},
      {QStringLiteral("active"), document.active},
  };
  return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

auto ParseClientProfileDocument(std::string_view snapshot_json, ClientProfileDocument* document,
                                std::string* error) -> bool {
  std::string local_error;
  auto parsed = ClientProfileDocument{};
  const auto ok = ParseClient(snapshot_json, &parsed, &local_error);
  if (!ok) {
    if (error != nullptr) {
      *error = local_error;
    }
    return false;
  }
  if (document != nullptr) {
    *document = std::move(parsed);
  }
  return true;
}

auto ValidateClientProfileSnapshotJson(const QByteArray& snapshot_json)
    -> DocumentValidator::Result {
  return ValidateWithParser(snapshot_json, ParseClient);
}

auto MakeEmptyClientProfileSnapshot(std::string_view document_id, std::string_view title)
    -> QByteArray {
  (void)document_id;
  ClientProfileDocument document;
  document.name = title.empty() ? std::string("Client") : std::string(title);
  return SerializeClientProfileDocument(document);
}

auto ClientProfilePlainTextFromSnapshot(const QByteArray& snapshot_json) -> std::string {
  ClientProfileDocument document;
  if (!ParseClientProfileDocument(std::string_view(snapshot_json.constData(),
                                                   static_cast<std::size_t>(snapshot_json.size())),
                                  &document, nullptr)) {
    return {};
  }
  return document.notes + "\n" + document.email + "\n" + document.phone;
}

auto SerializeColleagueProfileDocument(const ColleagueProfileDocument& document) -> QByteArray {
  QJsonObject root{
      {QStringLiteral("schema_version"), 1},
      {QStringLiteral("name"), QStr(document.name)},
      {QStringLiteral("email"), QStr(document.email)},
      {QStringLiteral("phone"), QStr(document.phone)},
      {QStringLiteral("notes"), QStr(document.notes)},
  };
  return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

auto ParseColleagueProfileDocument(std::string_view snapshot_json,
                                   ColleagueProfileDocument* document, std::string* error) -> bool {
  std::string local_error;
  auto parsed = ColleagueProfileDocument{};
  const auto ok = ParseColleague(snapshot_json, &parsed, &local_error);
  if (!ok) {
    if (error != nullptr) {
      *error = local_error;
    }
    return false;
  }
  if (document != nullptr) {
    *document = std::move(parsed);
  }
  return true;
}

auto ValidateColleagueProfileSnapshotJson(const QByteArray& snapshot_json)
    -> DocumentValidator::Result {
  return ValidateWithParser(snapshot_json, ParseColleague);
}

auto MakeEmptyColleagueProfileSnapshot(std::string_view document_id, std::string_view title)
    -> QByteArray {
  (void)document_id;
  ColleagueProfileDocument document;
  document.name = title.empty() ? std::string("Colleague") : std::string(title);
  return SerializeColleagueProfileDocument(document);
}

auto ColleagueProfilePlainTextFromSnapshot(const QByteArray& snapshot_json) -> std::string {
  ColleagueProfileDocument document;
  if (!ParseColleagueProfileDocument(
          std::string_view(snapshot_json.constData(),
                           static_cast<std::size_t>(snapshot_json.size())),
          &document, nullptr)) {
    return {};
  }
  return document.notes + "\n" + document.email + "\n" + document.phone;
}

auto SerializeColleagueGroupDocument(const ColleagueGroupDocument& document) -> QByteArray {
  QJsonObject root{
      {QStringLiteral("schema_version"), 1},
      {QStringLiteral("name"), QStr(document.name)},
      {QStringLiteral("member_ids"), JsonStringArray(document.member_ids)},
  };
  return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

auto ParseColleagueGroupDocument(std::string_view snapshot_json, ColleagueGroupDocument* document,
                                 std::string* error) -> bool {
  std::string local_error;
  auto parsed = ColleagueGroupDocument{};
  const auto ok = ParseGroup(snapshot_json, &parsed, &local_error);
  if (!ok) {
    if (error != nullptr) {
      *error = local_error;
    }
    return false;
  }
  if (document != nullptr) {
    *document = std::move(parsed);
  }
  return true;
}

auto ValidateColleagueGroupSnapshotJson(const QByteArray& snapshot_json)
    -> DocumentValidator::Result {
  return ValidateWithParser(snapshot_json, ParseGroup);
}

auto MakeEmptyColleagueGroupSnapshot(std::string_view document_id, std::string_view title)
    -> QByteArray {
  (void)document_id;
  ColleagueGroupDocument document;
  document.name = title.empty() ? std::string("Colleague group") : std::string(title);
  return SerializeColleagueGroupDocument(document);
}

auto ColleagueGroupPlainTextFromSnapshot(const QByteArray& snapshot_json) -> std::string {
  ColleagueGroupDocument document;
  if (!ParseColleagueGroupDocument(std::string_view(snapshot_json.constData(),
                                                    static_cast<std::size_t>(snapshot_json.size())),
                                   &document, nullptr)) {
    return {};
  }
  return document.name;
}

}  // namespace cppwiki::document
