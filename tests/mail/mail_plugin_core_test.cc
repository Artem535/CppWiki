#include <libical/ical.h>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#include "calendar/calendar_service.h"
#include "document/calendar_entities_schema.h"
#include "mail/mail_invitation.h"
#include "mail/mail_outbox.h"

namespace {

namespace calendar = cppwiki::calendar;
namespace document = cppwiki::document;
namespace mail = cppwiki::mail;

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
  event.start = "2026-01-05T09:00:00";
  event.end = "2026-01-05T10:00:00";
  event.timezone = "Europe/Moscow";
  event.recurrence.frequency = document::CalendarRecurrenceFrequency::kWeekly;
  event.recurrence.interval = 2;
  event.recurrence.weekdays = {1, 3};
  event.recurrence.until = "2026-01-31";
  event.recurrence.exclusions = {"2026-01-07T09:00:00"};
  event.participants = {
      {.type = document::CalendarParticipantType::kClient, .id = "client-1"},
      {.type = document::CalendarParticipantType::kColleague, .id = "colleague-1"},
      {.type = document::CalendarParticipantType::kGroup, .id = "group-1"},
  };
  return event;
}

auto MakeClients() -> std::vector<calendar::ClientProfileEntry> {
  calendar::ClientProfileEntry entry;
  entry.id = "client-1";
  entry.document.name = "Alice";
  entry.document.email = "alice@example.com";
  return {entry};
}

auto MakeColleagues() -> std::vector<calendar::ColleagueProfileEntry> {
  calendar::ColleagueProfileEntry first;
  first.id = "colleague-1";
  first.document.name = "Bob";
  first.document.email = "bob@example.com";
  calendar::ColleagueProfileEntry second;
  second.id = "colleague-2";
  second.document.name = "Carol";
  second.document.email = "carol@example.com";
  return {first, second};
}

auto MakeGroups() -> std::vector<calendar::ColleagueGroupEntry> {
  calendar::ColleagueGroupEntry group;
  group.id = "group-1";
  group.document.name = "Tuesday team";
  group.document.member_ids = {"colleague-1", "colleague-2"};
  return {group};
}

auto PropertyValue(icalcomponent* component, icalproperty_kind kind) -> std::string {
  auto* property = icalcomponent_get_first_property(component, kind);
  if (property == nullptr) {
    return {};
  }
  const auto* value = icalproperty_get_value_as_string(property);
  return value == nullptr ? std::string() : std::string(value);
}

auto CountProperties(icalcomponent* component, icalproperty_kind kind) -> int {
  int count = 0;
  for (auto* property = icalcomponent_get_first_property(component, kind); property != nullptr;
       property = icalcomponent_get_next_property(component, kind)) {
    ++count;
  }
  return count;
}

void TestInvitationBuildsRfc5545WithGroupExpansion() {
  std::string error;
  const auto invitation =
      mail::BuildMailInvitation(MakeEvent(), "event-1", MakeClients(), MakeColleagues(),
                                MakeGroups(), "Organizer", "organizer@example.com", 4, &error);
  Require(invitation.has_value(), "an invitation should be built: " + error);
  Require(invitation->recipients.size() == 3,
          "client, colleague and group members should be deduplicated to three recipients");
  Require(invitation->ics.find("BEGIN:VCALENDAR") != std::string::npos,
          "the invitation should contain an iCalendar object");
  Require(invitation->subject == "Invitation: Client session",
          "the invitation subject should carry the event title");

  auto* calendar = icalparser_parse_string(invitation->ics.c_str());
  Require(calendar != nullptr, "the generated ICS should parse with libical");
  Require(std::string(PropertyValue(calendar, ICAL_METHOD_PROPERTY)) == "REQUEST",
          "the VCALENDAR should be a REQUEST");
  auto* event = icalcomponent_get_first_component(calendar, ICAL_VEVENT_COMPONENT);
  Require(event != nullptr, "the parsed ICS should contain a VEVENT");
  Require(std::string(PropertyValue(event, ICAL_UID_PROPERTY)) == "event-1@cppwiki",
          "the VEVENT should have a stable UID");
  Require(std::string(PropertyValue(event, ICAL_SUMMARY_PROPERTY)) == "Client session",
          "the VEVENT summary should be the event title");
  Require(
      std::string(PropertyValue(event, ICAL_ORGANIZER_PROPERTY)) == "mailto:organizer@example.com",
      "the VEVENT should carry the organizer");
  Require(CountProperties(event, ICAL_ATTENDEE_PROPERTY) == 3,
          "the VEVENT should carry three attendees");
  Require(std::string(PropertyValue(event, ICAL_SEQUENCE_PROPERTY)) == "4",
          "the VEVENT sequence should carry the event content version");

  auto* rrule = icalcomponent_get_first_property(event, ICAL_RRULE_PROPERTY);
  Require(rrule != nullptr, "the recurring event should emit an RRULE");
  auto recurrence = icalproperty_get_rrule(rrule);
  char* recurrence_text = icalrecurrencetype_as_string_r(&recurrence);
  Require(recurrence_text != nullptr &&
              std::string(recurrence_text).find("FREQ=WEEKLY") != std::string::npos &&
              std::string(recurrence_text).find("INTERVAL=2") != std::string::npos &&
              std::string(recurrence_text).find("BYDAY=MO,WE") != std::string::npos &&
              std::string(recurrence_text).find("UNTIL=20260131T235959") != std::string::npos,
          "the RRULE should carry frequency, interval, weekdays and until");
  std::free(recurrence_text);
  Require(CountProperties(event, ICAL_EXDATE_PROPERTY) == 1,
          "the series exclusion should emit an EXDATE");

  icalcomponent_free(calendar);
}

void TestInvitationErrorsAreReadable() {
  std::string error;
  auto event = MakeEvent();
  event.participants.clear();
  auto invitation =
      mail::BuildMailInvitation(event, "event-1", MakeClients(), MakeColleagues(), MakeGroups(),
                                "Organizer", "organizer@example.com", 1, &error);
  Require(!invitation.has_value() && error.find("no participants with email") != std::string::npos,
          "an event without email recipients should be rejected with a readable error");

  auto clients = MakeClients();
  clients[0].document.email.clear();
  error.clear();
  invitation =
      mail::BuildMailInvitation(MakeEvent(), "event-1", clients, MakeColleagues(), MakeGroups(),
                                "Organizer", "organizer@example.com", 1, &error);
  Require(!invitation.has_value() && error.find("no valid email") != std::string::npos,
          "a direct participant without an email should be rejected with a readable error");

  error.clear();
  event = MakeEvent();
  event.participants = {{.type = document::CalendarParticipantType::kGroup, .id = "group-1"}};
  auto groups = MakeGroups();
  groups[0].document.member_ids = {"colleague-without-email"};
  invitation = mail::BuildMailInvitation(event, "event-1", MakeClients(), MakeColleagues(), groups,
                                         "Organizer", "organizer@example.com", 1, &error);
  Require(!invitation.has_value() &&
              error.find("no colleagues with email addresses") != std::string::npos,
          "a group with no email members should be rejected with a readable error");

  error.clear();
  invitation = mail::BuildMailInvitation(MakeEvent(), "event-1", MakeClients(), MakeColleagues(),
                                         MakeGroups(), "Organizer", "", 1, &error);
  Require(!invitation.has_value() && error.find("organizer email") != std::string::npos,
          "an empty organizer email should be rejected with a readable error");
}

void TestOutboxPersistsAndUpdatesStatus() {
  const auto directory = std::filesystem::temp_directory_path() / "cppwiki-mail-outbox-test";
  std::filesystem::remove_all(directory);
  const auto path = directory / "outbox.json";
  mail::MailOutbox outbox(path);
  std::string error;
  Require(outbox.Load(&error).empty(), "a missing outbox should load as empty");
  Require(error.empty(), "a missing outbox is not an error");

  std::string build_error;
  const auto invitation = mail::BuildMailInvitation(MakeEvent(), "event-1", MakeClients(),
                                                    MakeColleagues(), MakeGroups(), "Organizer",
                                                    "organizer@example.com", 1, &build_error);
  Require(invitation.has_value(), "the invitation should be built: " + build_error);
  const auto id = outbox.Queue(*invitation, &error);
  Require(id.has_value(), "the invitation should be queued: " + error);
  Require(std::filesystem::exists(path), "the outbox file should be written");

  auto entries = outbox.Load(&error);
  Require(entries.size() == 1 && entries[0].id == *id && entries[0].status == "queued" &&
              entries[0].invitation.ics == invitation->ics &&
              entries[0].invitation.recipients.size() == 3,
          "the outbox should round-trip the invitation and its queued status");
  Require(outbox.UpdateStatus(*id, "sent", "", &error),
          "the queued invitation should be markable sent: " + error);
  Require(outbox.Load(&error).front().status == "sent",
          "the outbox should persist the updated status");
}

void TestOutboxStatusAndRemoval() {
  const auto directory = std::filesystem::temp_directory_path() / "cppwiki-mail-outbox-test-2";
  std::filesystem::remove_all(directory);
  mail::MailOutbox outbox(directory / "outbox.json");
  std::string error;
  std::string build_error;
  const auto invitation = mail::BuildMailInvitation(MakeEvent(), "event-1", MakeClients(),
                                                    MakeColleagues(), MakeGroups(), "Organizer",
                                                    "organizer@example.com", 1, &build_error);
  Require(invitation.has_value(), "the invitation should be built");
  const auto id = outbox.Queue(*invitation, &error);
  Require(id.has_value(), "the invitation should be queued");
  Require(outbox.UpdateStatus(*id, "sent", "", &error),
          "the queued invitation status should update: " + error);
  auto entries = outbox.Load(&error);
  Require(entries.size() == 1 && entries[0].status == "sent", "the updated status should persist");
  Require(!outbox.Load(&error).empty(), "the outbox should still have the sent entry");
  Require(outbox.Remove(*id, &error), "the outbox entry should be removable: " + error);
  Require(outbox.Load(&error).empty(), "the outbox should be empty after removal");

  std::ofstream broken(directory / "outbox.json");
  broken << "not json";
  broken.close();
  Require(outbox.Load(&error).empty() && !error.empty(),
          "a corrupt outbox should return a readable error");
}

}  // namespace

int main() {
  TestInvitationBuildsRfc5545WithGroupExpansion();
  TestInvitationErrorsAreReadable();
  TestOutboxPersistsAndUpdatesStatus();
  TestOutboxStatusAndRemoval();
  std::cout << "mail plugin core tests passed\n";
  return EXIT_SUCCESS;
}
