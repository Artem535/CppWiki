#ifndef CPPWIKI_SRC_MAIL_EWS_TRANSPORT_H_
#define CPPWIKI_SRC_MAIL_EWS_TRANSPORT_H_

#include <string>
#include <vector>

#include "mail/mail_invitation.h"
#include "mail/mail_outbox.h"

namespace cppwiki::mail {

// Connection settings for the old on-prem Exchange EWS endpoint. The password is supplied by the
// platform Credentials facade; this struct is never serialized. `allowed_hosts` is the runtime
// copy of the manifest network allowlist built at plugin registration from the configured URL.
struct EwsConfig {
  std::string url;
  std::string domain;
  std::string username;
  std::string password;
  std::string auth = "ntlm";
  std::vector<std::string> allowed_hosts;
};

// Basic authentication login name: Exchange on-prem typically expects DOMAIN\username. The
// configured domain is prepended when the username does not already contain a domain separator
// (backslash) or an UPN (@). NTLM passes the domain separately to ews-cpp.
[[nodiscard]] auto EwsBasicLoginName(const EwsConfig& config) -> std::string;

// Validates the URL scheme/host allowlist, auth mode and required credentials before any EWS
// request. It never includes the password in an error message.
[[nodiscard]] auto ValidateEwsConfig(const EwsConfig& config, std::string* error) -> bool;

// Sends one invitation as an Exchange message with the libical-generated `invitation.ics`
// attached as `text/calendar`. It creates a draft, attaches the ICS, then sends the draft; the
// authenticated Exchange account is the sender. The function is blocking and uses ews-cpp
// (libcurl) directly; the caller is responsible for the host allowlist and credential lookup.
[[nodiscard]] auto SendEwsInvitation(const EwsConfig& config, const MailInvitation& invitation,
                                     std::string* error) -> bool;

// Sends every outbox entry whose status is not "sent" and updates each entry to "sent" or
// "error". Configuration/outbox-level failures return false without touching entries; per-entry
// send failures are counted in `failed` and are retried by a later call.
[[nodiscard]] auto SendQueuedEwsInvitations(const EwsConfig& config, MailOutbox& outbox, int* sent,
                                            int* failed, std::string* error) -> bool;

}  // namespace cppwiki::mail

#endif  // CPPWIKI_SRC_MAIL_EWS_TRANSPORT_H_
