#include "document/calendar_entities_schema.h"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

#include "document/document_kind_registry.h"

namespace {

namespace document = cppwiki::document;

void Require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

auto MakeEvent() -> document::CalendarEventDocument {
  document::CalendarEventDocument event;
  event.title = "Client session";
  event.description = "Weekly session";
  event.kind = document::CalendarEventKind::kWork;
  event.start = "2026-01-05T09:00:00";
  event.end = "2026-01-05T10:00:00";
  event.timezone = "Europe/Moscow";
  event.recurrence.frequency = document::CalendarRecurrenceFrequency::kWeekly;
  event.recurrence.interval = 2;
  event.recurrence.weekdays = {1, 3};
  event.recurrence.until = "2026-03-31";
  event.recurrence.exclusions = {"2026-01-07T09:00:00"};
  event.participants = {
      {.type = document::CalendarParticipantType::kClient, .id = "client-1"},
      {.type = document::CalendarParticipantType::kColleague, .id = "colleague-1"},
      {.type = document::CalendarParticipantType::kGroup, .id = "group-1"},
  };
  return event;
}

void TestEventRoundTripAndValidation() {
  const auto event = MakeEvent();
  const auto json = document::SerializeCalendarEventDocument(event);
  Require(!document::ValidateCalendarEventSnapshotJson(json).error.has_value(),
          "a valid event snapshot should validate");
  document::CalendarEventDocument parsed;
  std::string error;
  Require(document::ParseCalendarEventDocument(
              std::string_view(json.constData(), static_cast<std::size_t>(json.size())), &parsed,
              &error),
          "the event should parse: " + error);
  Require(parsed.title == event.title && parsed.description == event.description &&
              parsed.kind == event.kind && parsed.start == event.start && parsed.end == event.end &&
              parsed.timezone == event.timezone,
          "event fields should round-trip");
  Require(parsed.recurrence.frequency == document::CalendarRecurrenceFrequency::kWeekly &&
              parsed.recurrence.interval == 2 &&
              parsed.recurrence.weekdays == std::vector<int>({1, 3}) &&
              parsed.recurrence.until == "2026-03-31" &&
              parsed.recurrence.exclusions == std::vector<std::string>({"2026-01-07T09:00:00"}),
          "recurrence should round-trip");
  Require(parsed.participants.size() == 3 &&
              parsed.participants[0].type == document::CalendarParticipantType::kClient &&
              parsed.participants[1].type == document::CalendarParticipantType::kColleague &&
              parsed.participants[2].type == document::CalendarParticipantType::kGroup,
          "participants should round-trip");

  auto object = QJsonDocument::fromJson(json).object();
  object.insert(QStringLiteral("end"), QStringLiteral("2026-01-05T08:00:00"));
  Require(document::ValidateCalendarEventSnapshotJson(
              QJsonDocument(object).toJson(QJsonDocument::Compact))
              .error.has_value(),
          "an event ending before its start should be rejected");
  object = QJsonDocument::fromJson(json).object();
  auto recurrence = object.value(QStringLiteral("recurrence")).toObject();
  recurrence.insert(QStringLiteral("weekdays"), QJsonArray{1, 8});
  object.insert(QStringLiteral("recurrence"), recurrence);
  Require(document::ValidateCalendarEventSnapshotJson(
              QJsonDocument(object).toJson(QJsonDocument::Compact))
              .error.has_value(),
          "an out-of-range weekday should be rejected");
  Require(document::CalendarEventPlainTextFromSnapshot(json).find("Weekly session") !=
              std::string::npos,
          "event plain text should expose the description");
}

void TestContactRoundTrips() {
  document::ClientProfileDocument client;
  client.name = "Alice";
  client.email = "alice@example.com";
  client.phone = "123";
  client.notes = "Prefers mornings";
  client.birthday = "1990-05-01";
  const auto client_json = document::SerializeClientProfileDocument(client);
  Require(!document::ValidateClientProfileSnapshotJson(client_json).error.has_value(),
          "a valid client should validate");
  document::ClientProfileDocument client_parsed;
  Require(
      document::ParseClientProfileDocument(
          std::string_view(client_json.constData(), static_cast<std::size_t>(client_json.size())),
          &client_parsed, nullptr),
      "a client should parse");
  Require(client_parsed.name == client.name && client_parsed.birthday == client.birthday &&
              client_parsed.active,
          "client fields should round-trip");

  document::ColleagueProfileDocument colleague;
  colleague.name = "Bob";
  colleague.email = "bob@example.com";
  const auto colleague_json = document::SerializeColleagueProfileDocument(colleague);
  Require(!document::ValidateColleagueProfileSnapshotJson(colleague_json).error.has_value(),
          "a valid colleague should validate");
  document::ColleagueProfileDocument colleague_parsed;
  Require(document::ParseColleagueProfileDocument(
              std::string_view(colleague_json.constData(),
                               static_cast<std::size_t>(colleague_json.size())),
              &colleague_parsed, nullptr),
          "a colleague should parse");
  Require(colleague_parsed.name == "Bob", "colleague fields should round-trip");

  document::ColleagueGroupDocument group;
  group.name = "Tuesday team";
  group.member_ids = {"colleague-1", "colleague-2"};
  const auto group_json = document::SerializeColleagueGroupDocument(group);
  Require(!document::ValidateColleagueGroupSnapshotJson(group_json).error.has_value(),
          "a valid colleague group should validate");
  document::ColleagueGroupDocument group_parsed;
  Require(document::ParseColleagueGroupDocument(
              std::string_view(group_json.constData(), static_cast<std::size_t>(group_json.size())),
              &group_parsed, nullptr),
          "a group should parse");
  Require(group_parsed.name == group.name && group_parsed.member_ids == group.member_ids,
          "group fields should round-trip");
  group.member_ids.push_back("colleague-1");
  Require(
      document::ValidateColleagueGroupSnapshotJson(document::SerializeColleagueGroupDocument(group))
          .error.has_value(),
      "duplicate group members should be rejected");
}

void TestTemplatesAndRegisteredKinds() {
  const auto event = document::MakeEmptyCalendarEventSnapshot("id", "Empty");
  Require(!document::ValidateCalendarEventSnapshotJson(event).error.has_value(),
          "the event template should validate");
  const auto client = document::MakeEmptyClientProfileSnapshot("id", "Empty");
  Require(!document::ValidateClientProfileSnapshotJson(client).error.has_value(),
          "the client template should validate");
  const auto colleague = document::MakeEmptyColleagueProfileSnapshot("id", "Empty");
  Require(!document::ValidateColleagueProfileSnapshotJson(colleague).error.has_value(),
          "the colleague template should validate");
  const auto group = document::MakeEmptyColleagueGroupSnapshot("id", "Empty");
  Require(!document::ValidateColleagueGroupSnapshotJson(group).error.has_value(),
          "the group template should validate");

  const auto& registry = document::DocumentKindRegistry::Default();
  for (const auto kind :
       {document::DocumentKind::kCalendarEvent, document::DocumentKind::kClientProfile,
        document::DocumentKind::kColleagueProfile, document::DocumentKind::kColleagueGroup}) {
    const auto* descriptor = registry.Find(kind);
    Require(descriptor != nullptr && descriptor->validator != nullptr &&
                descriptor->plain_text != nullptr,
            "each calendar kind should be registered with validator and plain text");
  }
}

}  // namespace

int main() {
  TestEventRoundTripAndValidation();
  TestContactRoundTrips();
  TestTemplatesAndRegisteredKinds();
  std::cout << "calendar entity schema tests passed\n";
  return EXIT_SUCCESS;
}
