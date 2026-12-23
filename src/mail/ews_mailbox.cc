#include "mail/ews_mailbox.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ews/ews.hpp>
#include <memory>
#include <mutex>
#include <string_view>
#include <utility>

namespace cppwiki::mail {
namespace {

void EnsureEwsInitialized() {
  static std::once_flag once;
  std::call_once(once, [] { ews::set_up(); });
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
  service->set_timeout(std::chrono::seconds(30));
  return service;
}

auto FolderId(EwsMailFolder folder) -> ews::distinguished_folder_id {
  switch (folder) {
    case EwsMailFolder::kInbox:
      return ews::standard_folder::inbox;
    case EwsMailFolder::kSent:
      return ews::standard_folder::sent_items;
    case EwsMailFolder::kDrafts:
      return ews::standard_folder::drafts;
    case EwsMailFolder::kDeleted:
      return ews::standard_folder::deleted_items;
  }
  return ews::standard_folder::inbox;
}

auto EncodeItemId(const ews::item_id& id) -> std::string {
  return id.id() + "|" + id.change_key();
}

auto DecodeItemId(std::string_view token) -> ews::item_id {
  const auto separator = token.find('|');
  if (separator == std::string_view::npos) {
    return ews::item_id(std::string(token));
  }
  return ews::item_id(std::string(token.substr(0, separator)),
                      std::string(token.substr(separator + 1)));
}

auto MailboxFromEws(const ews::mailbox& mailbox) -> EwsMailRecipient {
  return EwsMailRecipient{.name = mailbox.name(), .email = mailbox.value()};
}

auto RecipientsFromEws(const std::vector<ews::mailbox>& mailboxes)
    -> std::vector<EwsMailRecipient> {
  std::vector<EwsMailRecipient> recipients;
  recipients.reserve(mailboxes.size());
  for (const auto& mailbox : mailboxes) {
    if (!mailbox.none()) {
      recipients.push_back(MailboxFromEws(mailbox));
    }
  }
  return recipients;
}

auto SummaryFromMessage(const ews::message& message) -> EwsMailSummary {
  EwsMailSummary summary;
  summary.id = EncodeItemId(message.get_item_id());
  summary.subject = message.get_subject();
  const auto from = message.get_from().none() ? message.get_sender() : message.get_from();
  if (!from.none()) {
    summary.sender_name = from.name();
    summary.sender_email = from.value();
  }
  summary.display_to = message.get_display_to();
  summary.to = RecipientsFromEws(message.get_to_recipients());
  summary.date_received = message.get_date_time_received().to_string();
  summary.is_read = message.is_read();
  summary.has_attachments = message.has_attachments();
  return summary;
}

auto Fail(std::string* error, std::string message) -> bool {
  if (error != nullptr) {
    *error = std::move(message);
  }
  return false;
}

auto ValidateMailConfig(const EwsConfig& config, std::string* error) -> bool {
  return ValidateEwsConfig(config, error);
}

}  // namespace

auto EwsMailFolderKey(EwsMailFolder folder) -> std::string_view {
  switch (folder) {
    case EwsMailFolder::kInbox:
      return "inbox";
    case EwsMailFolder::kSent:
      return "sent";
    case EwsMailFolder::kDrafts:
      return "drafts";
    case EwsMailFolder::kDeleted:
      return "deleted";
  }
  return "inbox";
}

auto ParseEwsMailFolder(std::string_view key, EwsMailFolder* folder) -> bool {
  if (key == "inbox") {
    *folder = EwsMailFolder::kInbox;
  } else if (key == "sent") {
    *folder = EwsMailFolder::kSent;
  } else if (key == "drafts") {
    *folder = EwsMailFolder::kDrafts;
  } else if (key == "deleted") {
    *folder = EwsMailFolder::kDeleted;
  } else {
    return false;
  }
  return true;
}

auto ListEwsMessages(const EwsConfig& config, EwsMailFolder folder, std::uint32_t offset,
                     std::uint32_t limit, EwsMailList* messages, std::string* error) -> bool {
  if (messages == nullptr) {
    return Fail(error, "The mailbox response destination is invalid.");
  }
  *messages = EwsMailList{};
  if (!ValidateMailConfig(config, error)) {
    return false;
  }
  if (limit == 0 || limit > 100) {
    return Fail(error, "The mailbox page size must be between 1 and 100.");
  }
  try {
    auto service = MakeService(config);
    ews::paging_view view(limit, offset, ews::paging_base_point::end);
    const auto ids = service->find_item(FolderId(folder), view);
    if (ids.empty()) {
      messages->offset = offset;
      return true;
    }
    const auto items = service->get_messages(ids, ews::item_shape(ews::base_shape::all_properties));
    messages->messages.reserve(items.size());
    for (const auto& message : items) {
      messages->messages.push_back(SummaryFromMessage(message));
    }
    std::stable_sort(messages->messages.begin(), messages->messages.end(),
                     [](const auto& left, const auto& right) {
                       return left.date_received > right.date_received;
                     });
    messages->offset = offset;
    messages->has_more = ids.size() >= limit;
    return true;
  } catch (const std::exception& exception) {
    return Fail(error,
                "EWS mailbox list failed: " + SanitizeError(exception.what(), config.password));
  }
}

auto GetEwsMessage(const EwsConfig& config, std::string_view item_id_token, EwsMailDetail* detail,
                   std::string* error) -> bool {
  if (detail == nullptr) {
    return Fail(error, "The message response destination is invalid.");
  }
  *detail = EwsMailDetail{};
  if (!ValidateMailConfig(config, error)) {
    return false;
  }
  try {
    auto service = MakeService(config);
    const auto item_id = DecodeItemId(item_id_token);
    auto message = service->get_message(item_id, ews::item_shape(ews::base_shape::all_properties));
    detail->summary = SummaryFromMessage(message);
    detail->cc = RecipientsFromEws(message.get_cc_recipients());
    detail->bcc = RecipientsFromEws(message.get_bcc_recipients());
    const auto body = message.get_body();
    detail->body = body.content();
    detail->body_type = body.type() == ews::body_type::html ? "html" : "text";
    for (const auto& attachment : message.get_attachments()) {
      detail->attachments.push_back(EwsMailAttachment{
          .id = attachment.id().id(),
          .name = attachment.name(),
          .content_type = attachment.content_type(),
          .size = attachment.content_size(),
          .inline_attachment = attachment.is_inline(),
      });
    }
    detail->summary.has_attachments = !detail->attachments.empty();
    if (!message.is_read()) {
      try {
        const auto prop = ews::property(ews::message_property_path::is_read, true);
        service->update_item(item_id, prop);
        detail->summary.is_read = true;
      } catch (const std::exception&) {
        // Reading must still work if the server rejects a read-state update.
      }
    }
    return true;
  } catch (const std::exception& exception) {
    return Fail(error,
                "EWS message fetch failed: " + SanitizeError(exception.what(), config.password));
  }
}

auto SendEwsMessage(const EwsConfig& config, const EwsMailSendRequest& request, std::string* error)
    -> bool {
  if (!ValidateMailConfig(config, error)) {
    return false;
  }
  if (request.to.empty() && request.cc.empty() && request.bcc.empty()) {
    return Fail(error, "Add at least one recipient before sending.");
  }
  for (const auto* list : {&request.to, &request.cc, &request.bcc}) {
    for (const auto& recipient : *list) {
      if (recipient.email.empty() || recipient.email.find('@') == std::string::npos) {
        return Fail(error, "The recipient email address is invalid: " + recipient.email);
      }
    }
  }
  try {
    auto service = MakeService(config);
    ews::message message;
    message.set_subject(request.subject);
    message.set_body(ews::body(
        request.body, request.body_is_html ? ews::body_type::html : ews::body_type::plain_text));
    const auto to_ews = [](const std::vector<EwsMailRecipient>& recipients) {
      std::vector<ews::mailbox> result;
      result.reserve(recipients.size());
      for (const auto& recipient : recipients) {
        result.emplace_back(recipient.email, recipient.name);
      }
      return result;
    };
    if (!request.to.empty()) {
      message.set_to_recipients(to_ews(request.to));
    }
    if (!request.cc.empty()) {
      message.set_cc_recipients(to_ews(request.cc));
    }
    if (!request.bcc.empty()) {
      message.set_bcc_recipients(to_ews(request.bcc));
    }
    service->create_item(message, ews::message_disposition::send_and_save_copy);
    return true;
  } catch (const std::exception& exception) {
    return Fail(error, "EWS send failed: " + SanitizeError(exception.what(), config.password));
  }
}

auto DeleteEwsMessage(const EwsConfig& config, std::string_view item_id_token, std::string* error)
    -> bool {
  if (!ValidateMailConfig(config, error)) {
    return false;
  }
  try {
    auto service = MakeService(config);
    service->delete_item(DecodeItemId(item_id_token), ews::delete_type::move_to_deleted_items);
    return true;
  } catch (const std::exception& exception) {
    return Fail(error, "EWS delete failed: " + SanitizeError(exception.what(), config.password));
  }
}

auto DownloadEwsAttachment(const EwsConfig& config, std::string_view attachment_id,
                           EwsMailAttachmentData* attachment, std::string* error) -> bool {
  if (attachment == nullptr) {
    return Fail(error, "The attachment response destination is invalid.");
  }
  *attachment = EwsMailAttachmentData{};
  if (!ValidateMailConfig(config, error)) {
    return false;
  }
  try {
    auto service = MakeService(config);
    const auto downloaded = service->get_attachment(ews::attachment_id(std::string(attachment_id)));
    if (downloaded.get_type() != ews::attachment::type::file) {
      return Fail(error, "Only file attachments can be saved.");
    }
    attachment->name = downloaded.name();
    attachment->content_type = downloaded.content_type();
    attachment->base64 = downloaded.content();
    attachment->size = downloaded.content_size();
    return true;
  } catch (const std::exception& exception) {
    return Fail(error, "EWS attachment download failed: " +
                           SanitizeError(exception.what(), config.password));
  }
}

}  // namespace cppwiki::mail
