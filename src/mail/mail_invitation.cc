#include "mail/mail_invitation.h"

#include <libical/ical.h>

#include <QDate>
#include <QDateTime>
#include <QString>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cppwiki::mail {
namespace {

auto QStr(std::string_view value) -> QString {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

auto IsValidEmail(const std::string& email) -> bool {
  return email.find('@') != std::string::npos && email.find('@') != 0 &&
         email.find('@') + 1 < email.size();
}

auto Lowercase(std::string value) -> std::string {
  std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
    return static_cast<char>(std::tolower(character));
  });
  return value;
}

auto MakeLocalTime(const std::string& value, bool date_only) -> std::optional<struct icaltimetype> {
  const auto parsed = QDateTime::fromString(QStr(value), Qt::ISODate);
  if (!parsed.isValid()) {
    return std::nullopt;
  }
  const auto text = (date_only ? parsed.date().toString(QStringLiteral("yyyyMMdd"))
                               : parsed.toString(QStringLiteral("yyyyMMddTHHmmss")))
                        .toStdString();
  const auto time = icaltime_from_string(text.c_str());
  if (time.year == 0) {
    return std::nullopt;
  }
  return time;
}

auto IcalParameter(const std::string& name) -> icalparameter* {
  return name.empty() ? nullptr : icalparameter_new_cn(name.c_str());
}

auto WeekdayCode(int weekday) -> std::optional<const char*> {
  switch (weekday) {
    case 1:
      return "MO";
    case 2:
      return "TU";
    case 3:
      return "WE";
    case 4:
      return "TH";
    case 5:
      return "FR";
    case 6:
      return "SA";
    case 7:
      return "SU";
    default:
      return std::nullopt;
  }
}

auto ResolveRecipients(const document::CalendarEventDocument& event,
                       const std::vector<calendar::ClientProfileEntry>& clients,
                       const std::vector<calendar::ColleagueProfileEntry>& colleagues,
                       const std::vector<calendar::ColleagueGroupEntry>& groups,
                       const std::string& organizer_email, std::string* error)
    -> std::optional<std::vector<MailRecipient>> {
  std::map<std::string, std::string> client_emails;
  for (const auto& client : clients) {
    client_emails[client.id] = client.document.email;
  }
  std::map<std::string, std::string> colleague_emails;
  for (const auto& colleague : colleagues) {
    colleague_emails[colleague.id] = colleague.document.email;
  }
  std::map<std::string, const calendar::ColleagueGroupEntry*> group_by_id;
  for (const auto& group : groups) {
    group_by_id[group.id] = &group;
  }

  std::map<std::string, MailRecipient> recipients;
  const auto add_recipient = [&recipients](const std::string& email,
                                           const std::string& name) -> bool {
    if (!IsValidEmail(email)) {
      return false;
    }
    const auto key = Lowercase(email);
    recipients.try_emplace(key, MailRecipient{.email = email, .name = name});
    return true;
  };

  for (const auto& participant : event.participants) {
    if (participant.type == document::CalendarParticipantType::kClient) {
      const auto found = client_emails.find(participant.id);
      if (found == client_emails.end()) {
        if (error != nullptr) {
          *error = "Calendar participant client '" + participant.id + "' was not found.";
        }
        return std::nullopt;
      }
      const auto client =
          std::find_if(clients.begin(), clients.end(),
                       [&participant](const auto& entry) { return entry.id == participant.id; });
      const auto name = client == clients.end() ? std::string() : client->document.name;
      if (!add_recipient(found->second, name)) {
        if (error != nullptr) {
          *error = "Client '" + name + "' has no valid email address for the invitation.";
        }
        return std::nullopt;
      }
    } else if (participant.type == document::CalendarParticipantType::kColleague) {
      const auto found = colleague_emails.find(participant.id);
      if (found == colleague_emails.end()) {
        if (error != nullptr) {
          *error = "Calendar participant colleague '" + participant.id + "' was not found.";
        }
        return std::nullopt;
      }
      const auto colleague =
          std::find_if(colleagues.begin(), colleagues.end(),
                       [&participant](const auto& entry) { return entry.id == participant.id; });
      const auto name = colleague == colleagues.end() ? std::string() : colleague->document.name;
      if (!add_recipient(found->second, name)) {
        if (error != nullptr) {
          *error = "Colleague '" + name + "' has no valid email address for the invitation.";
        }
        return std::nullopt;
      }
    } else {
      const auto found = group_by_id.find(participant.id);
      if (found == group_by_id.end()) {
        if (error != nullptr) {
          *error = "Calendar participant group '" + participant.id + "' was not found.";
        }
        return std::nullopt;
      }
      bool added = false;
      for (const auto& member_id : found->second->document.member_ids) {
        const auto member = colleague_emails.find(member_id);
        if (member == colleague_emails.end()) {
          continue;
        }
        const auto colleague =
            std::find_if(colleagues.begin(), colleagues.end(),
                         [&member_id](const auto& entry) { return entry.id == member_id; });
        const auto name = colleague == colleagues.end() ? std::string() : colleague->document.name;
        added = add_recipient(member->second, name) || added;
      }
      if (!added) {
        if (error != nullptr) {
          *error = "Group '" + found->second->document.name +
                   "' has no colleagues with email addresses for the invitation.";
        }
        return std::nullopt;
      }
    }
  }

  const auto organizer_key = Lowercase(organizer_email);
  for (auto it = recipients.begin(); it != recipients.end();) {
    if (it->first == organizer_key) {
      it = recipients.erase(it);
    } else {
      ++it;
    }
  }
  if (recipients.empty()) {
    if (error != nullptr) {
      *error = "The event has no participants with email addresses for the invitation.";
    }
    return std::nullopt;
  }

  std::vector<MailRecipient> result;
  result.reserve(recipients.size());
  for (auto& [key, recipient] : recipients) {
    (void)key;
    result.push_back(std::move(recipient));
  }
  return result;
}

auto AddProperty(icalcomponent* component, icalproperty* property) -> void {
  icalcomponent_add_property(component, property);
}

auto BuildIcs(const document::CalendarEventDocument& event, const std::string& event_id,
              const std::string& organizer_name, const std::string& organizer_email,
              const std::vector<MailRecipient>& recipients, std::int64_t sequence, std::string* ics)
    -> bool {
  const auto date_only = event.all_day;
  const auto start = MakeLocalTime(event.start, date_only);
  const auto end = MakeLocalTime(event.end, date_only);
  if (!start || !end) {
    return false;
  }

  auto* calendar = icalcomponent_new_vcalendar();
  if (calendar == nullptr) {
    return false;
  }
  AddProperty(calendar, icalproperty_new_version("2.0"));
  AddProperty(calendar, icalproperty_new_prodid("-//CppWiki//Mail//EN"));
  AddProperty(calendar, icalproperty_new_calscale("GREGORIAN"));
  AddProperty(calendar, icalproperty_new_method(ICAL_METHOD_REQUEST));

  auto* vevent = icalcomponent_new_vevent();
  AddProperty(vevent, icalproperty_new_uid((event_id + "@cppwiki").c_str()));
  AddProperty(vevent, icalproperty_new_dtstamp(
                          icaltime_current_time_with_zone(icaltimezone_get_utc_timezone())));
  AddProperty(vevent, icalproperty_new_dtstart(*start));
  AddProperty(vevent, icalproperty_new_dtend(*end));
  AddProperty(vevent, icalproperty_new_summary(event.title.c_str()));
  if (!event.description.empty()) {
    AddProperty(vevent, icalproperty_new_description(event.description.c_str()));
  }
  AddProperty(vevent, icalproperty_new_sequence(static_cast<int>(sequence)));
  AddProperty(vevent, icalproperty_new_status(ICAL_STATUS_CONFIRMED));

  auto* organizer = icalproperty_new_organizer(("mailto:" + organizer_email).c_str());
  if (!organizer_name.empty()) {
    if (auto* parameter = IcalParameter(organizer_name)) {
      icalproperty_set_parameter(organizer, parameter);
    }
  }
  AddProperty(vevent, organizer);

  for (const auto& recipient : recipients) {
    auto* attendee = icalproperty_new_attendee(("mailto:" + recipient.email).c_str());
    if (auto* parameter = IcalParameter(recipient.name)) {
      icalproperty_set_parameter(attendee, parameter);
    }
    icalproperty_set_parameter(attendee, icalparameter_new_role(ICAL_ROLE_REQPARTICIPANT));
    icalproperty_set_parameter(attendee, icalparameter_new_partstat(ICAL_PARTSTAT_NEEDSACTION));
    icalproperty_set_parameter(attendee, icalparameter_new_rsvp(ICAL_RSVP_TRUE));
    AddProperty(vevent, attendee);
  }

  if (event.recurrence.frequency != document::CalendarRecurrenceFrequency::kNone) {
    std::string rrule = "FREQ=";
    switch (event.recurrence.frequency) {
      case document::CalendarRecurrenceFrequency::kNone:
        break;
      case document::CalendarRecurrenceFrequency::kDaily:
        rrule += "DAILY";
        break;
      case document::CalendarRecurrenceFrequency::kWeekly:
        rrule += "WEEKLY";
        break;
      case document::CalendarRecurrenceFrequency::kMonthly:
        rrule += "MONTHLY";
        break;
      case document::CalendarRecurrenceFrequency::kYearly:
        rrule += "YEARLY";
        break;
    }
    if (event.recurrence.interval > 1) {
      rrule += ";INTERVAL=" + std::to_string(event.recurrence.interval);
    }
    if (event.recurrence.frequency == document::CalendarRecurrenceFrequency::kWeekly &&
        !event.recurrence.weekdays.empty()) {
      rrule += ";BYDAY=";
      bool first = true;
      for (const auto weekday : event.recurrence.weekdays) {
        const auto code = WeekdayCode(weekday);
        if (!code) {
          continue;
        }
        if (!first) {
          rrule += ",";
        }
        rrule += *code;
        first = false;
      }
    }
    if (!event.recurrence.until.empty()) {
      const auto until_date = QDate::fromString(QStr(event.recurrence.until), Qt::ISODate);
      if (until_date.isValid()) {
        rrule += ";UNTIL=" + until_date.toString(QStringLiteral("yyyyMMdd")).toStdString();
        if (!date_only) {
          rrule += "T235959";
        }
      }
    }
    auto recurrence = icalrecurrencetype_from_string(rrule.c_str());
    AddProperty(vevent, icalproperty_new_rrule(recurrence));
    icalrecurrencetype_clear(&recurrence);

    for (const auto& exclusion : event.recurrence.exclusions) {
      const auto exclusion_time = MakeLocalTime(exclusion, date_only);
      if (exclusion_time) {
        AddProperty(vevent, icalproperty_new_exdate(*exclusion_time));
      }
    }
  }

  icalcomponent_add_component(calendar, vevent);
  char* serialized = icalcomponent_as_ical_string_r(calendar);
  if (serialized == nullptr) {
    icalcomponent_free(calendar);
    return false;
  }
  *ics = serialized;
  std::free(serialized);
  icalcomponent_free(calendar);
  return true;
}

}  // namespace

auto BuildMailInvitation(const document::CalendarEventDocument& event, const std::string& event_id,
                         const std::vector<calendar::ClientProfileEntry>& clients,
                         const std::vector<calendar::ColleagueProfileEntry>& colleagues,
                         const std::vector<calendar::ColleagueGroupEntry>& groups,
                         const std::string& organizer_name, const std::string& organizer_email,
                         std::int64_t sequence, std::string* error)
    -> std::optional<MailInvitation> {
  if (organizer_email.empty() || !IsValidEmail(organizer_email)) {
    if (error != nullptr) {
      *error = "Set a valid organizer email in Settings -> Mail before creating invitations.";
    }
    return std::nullopt;
  }
  auto recipients = ResolveRecipients(event, clients, colleagues, groups, organizer_email, error);
  if (!recipients) {
    return std::nullopt;
  }
  std::string ics;
  if (!BuildIcs(event, event_id, organizer_name, organizer_email, *recipients, sequence, &ics)) {
    if (error != nullptr) {
      *error = "Could not build the iCalendar invitation for this event.";
    }
    return std::nullopt;
  }

  MailInvitation invitation;
  invitation.event_id = event_id;
  invitation.event_title = event.title;
  invitation.subject = "Invitation: " + event.title;
  invitation.body = "You are invited to " + event.title + ".\n\nStart: " + event.start +
                    "\nEnd: " + event.end +
                    (event.timezone.empty() ? "" : "\nTime zone: " + event.timezone) +
                    (event.description.empty() ? "" : "\n\n" + event.description) +
                    "\n\nPlease respond to the attached calendar invitation.";
  invitation.ics = std::move(ics);
  invitation.recipients = std::move(*recipients);
  invitation.organizer_email = organizer_email;
  invitation.organizer_name = organizer_name;
  return invitation;
}

}  // namespace cppwiki::mail
