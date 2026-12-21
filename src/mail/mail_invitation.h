#ifndef CPPWIKI_SRC_MAIL_MAIL_INVITATION_H_
#define CPPWIKI_SRC_MAIL_MAIL_INVITATION_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "calendar/calendar_service.h"
#include "document/calendar_entities_schema.h"

namespace cppwiki::mail {

struct MailRecipient {
  std::string email;
  std::string name;
};

// A provider-neutral calendar invitation. The `.ics` body is built with libical and can be
// attached to a mail message by an EWS/Graph/SMTP transport later.
struct MailInvitation {
  std::string event_id;
  std::string event_title;
  std::string subject;
  std::string body;
  std::string ics;
  std::vector<MailRecipient> recipients;
  std::string organizer_email;
  std::string organizer_name;
};

// Builds a METHOD:REQUEST invitation for a calendar event. Clients, colleagues and groups are
// resolved to attendee email addresses; a group is expanded to its colleague members. Direct
// participants without an email are a readable error; members of a group without an email are
// skipped. The event's recurrence becomes RRULE/EXDATE in the ICS. `sequence` should be the
// event document content version so a later transport can send updates.
[[nodiscard]] auto BuildMailInvitation(
    const document::CalendarEventDocument& event, const std::string& event_id,
    const std::vector<calendar::ClientProfileEntry>& clients,
    const std::vector<calendar::ColleagueProfileEntry>& colleagues,
    const std::vector<calendar::ColleagueGroupEntry>& groups, const std::string& organizer_name,
    const std::string& organizer_email, std::int64_t sequence, std::string* error)
    -> std::optional<MailInvitation>;

}  // namespace cppwiki::mail

#endif  // CPPWIKI_SRC_MAIL_MAIL_INVITATION_H_
