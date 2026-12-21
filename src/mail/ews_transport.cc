#include "mail/ews_transport.h"

#include <QByteArray>
#include <QUrl>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <ews/ews.hpp>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace cppwiki::mail {
namespace {

auto QStr(std::string_view value) -> QString {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

auto Lowercase(std::string value) -> std::string {
  std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
    return static_cast<char>(std::tolower(character));
  });
  return value;
}

auto HostAllowed(std::string_view host, const std::vector<std::string>& allowed_hosts) -> bool {
  const auto lower_host = Lowercase(std::string(host));
  return std::any_of(
      allowed_hosts.begin(), allowed_hosts.end(),
      [&lower_host](const std::string& allowed) { return Lowercase(allowed) == lower_host; });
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

}  // namespace

auto EwsBasicLoginName(const EwsConfig& config) -> std::string {
  if (config.domain.empty() || config.username.find('\\') != std::string::npos ||
      config.username.find('@') != std::string::npos) {
    return config.username;
  }
  return config.domain + "\\" + config.username;
}

auto ValidateEwsConfig(const EwsConfig& config, std::string* error) -> bool {
  const auto fail = [error](std::string message) {
    if (error != nullptr) {
      *error = std::move(message);
    }
    return false;
  };
  const auto url = QUrl(QStr(config.url));
  if (config.url.empty() || !url.isValid() ||
      (url.scheme() != QStringLiteral("https") && url.scheme() != QStringLiteral("http")) ||
      url.host().isEmpty()) {
    return fail("Set a valid EWS URL in Settings -> Mail.");
  }
  if (config.allowed_hosts.empty() ||
      !HostAllowed(url.host().toStdString(), config.allowed_hosts)) {
    return fail(
        "The EWS URL host is not allowed by the mail plugin manifest. Set the EWS URL "
        "and restart the application.");
  }
  if (config.username.empty()) {
    return fail("Set the EWS username in Settings -> Mail.");
  }
  if (config.password.empty()) {
    return fail("Set the EWS password in Settings -> Mail.");
  }
  if (config.auth != "ntlm" && config.auth != "basic") {
    return fail("The EWS auth mode must be 'ntlm' or 'basic'.");
  }
  return true;
}

auto SendEwsInvitation(const EwsConfig& config, const MailInvitation& invitation,
                       std::string* error) -> bool {
  if (error != nullptr) {
    error->clear();
  }
  if (!ValidateEwsConfig(config, error)) {
    return false;
  }
  try {
    EnsureEwsInitialized();
    std::unique_ptr<ews::service> service;
    if (config.auth == "basic") {
      service = std::make_unique<ews::service>(
          config.url, ews::basic_credentials(EwsBasicLoginName(config), config.password));
    } else {
      service = std::make_unique<ews::service>(config.url, config.domain, config.username,
                                               config.password);
    }
    service->set_timeout(std::chrono::seconds(30));

    ews::message message;
    message.set_subject(invitation.subject);
    message.set_body(ews::body(invitation.body));
    std::vector<ews::mailbox> recipients;
    recipients.reserve(invitation.recipients.size());
    for (const auto& recipient : invitation.recipients) {
      recipients.emplace_back(recipient.email, recipient.name);
    }
    if (recipients.empty()) {
      if (error != nullptr) {
        *error = "The invitation has no recipients.";
      }
      return false;
    }
    message.set_to_recipients(recipients);

    const auto draft = service->create_item(message, ews::message_disposition::save_only);
    if (!draft.valid()) {
      if (error != nullptr) {
        *error = "EWS did not return a saved draft for the invitation.";
      }
      return false;
    }
    const auto encoded_ics = QByteArray::fromStdString(invitation.ics).toBase64().toStdString();
    const auto attachment = ews::attachment::from_base64(
        encoded_ics, "text/calendar; method=REQUEST; charset=UTF-8", "invitation.ics");
    service->create_attachment(draft, attachment);
    service->send_item(draft);
    return true;
  } catch (const std::exception& exception) {
    if (error != nullptr) {
      *error = "EWS send failed: " + SanitizeError(exception.what(), config.password);
    }
    return false;
  }
}

auto SendQueuedEwsInvitations(const EwsConfig& config, MailOutbox& outbox, int* sent_count,
                              int* failed_count, std::string* error) -> bool {
  if (sent_count != nullptr) {
    *sent_count = 0;
  }
  if (failed_count != nullptr) {
    *failed_count = 0;
  }
  if (!ValidateEwsConfig(config, error)) {
    return false;
  }
  auto entries = outbox.Load(error);
  if (error != nullptr && !error->empty()) {
    return false;
  }
  int sent = 0;
  int failed = 0;
  for (const auto& entry : entries) {
    if (entry.status == "sent") {
      continue;
    }
    std::string send_error;
    if (SendEwsInvitation(config, entry.invitation, &send_error)) {
      std::string update_error;
      if (!outbox.UpdateStatus(entry.id, "sent", "", &update_error)) {
        if (error != nullptr && error->empty()) {
          *error = update_error;
        }
        ++failed;
      } else {
        ++sent;
      }
    } else {
      std::string update_error;
      if (!outbox.UpdateStatus(entry.id, "error", send_error, &update_error)) {
        if (error != nullptr && error->empty()) {
          *error = update_error;
        }
      }
      ++failed;
    }
  }
  if (sent_count != nullptr) {
    *sent_count = sent;
  }
  if (failed_count != nullptr) {
    *failed_count = failed;
  }
  return true;
}

}  // namespace cppwiki::mail
