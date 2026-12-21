#ifndef CPPWIKI_SRC_MAIL_EWS_MAILBOX_H_
#define CPPWIKI_SRC_MAIL_EWS_MAILBOX_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "mail/ews_transport.h"

namespace cppwiki::mail {

enum class EwsMailFolder {
  kInbox,
  kSent,
  kDrafts,
  kDeleted,
};

[[nodiscard]] auto EwsMailFolderKey(EwsMailFolder folder) -> std::string_view;
[[nodiscard]] auto ParseEwsMailFolder(std::string_view key, EwsMailFolder* folder) -> bool;

struct EwsMailRecipient {
  std::string name;
  std::string email;
};

struct EwsMailAttachment {
  std::string id;
  std::string name;
  std::string content_type;
  std::size_t size = 0;
  bool inline_attachment = false;
};

struct EwsMailSummary {
  std::string id;
  std::string subject;
  std::string sender_name;
  std::string sender_email;
  std::string display_to;
  std::vector<EwsMailRecipient> to;
  std::string date_received;
  bool is_read = false;
  bool has_attachments = false;
};

struct EwsMailDetail {
  EwsMailSummary summary;
  std::vector<EwsMailRecipient> cc;
  std::vector<EwsMailRecipient> bcc;
  std::string body;
  std::string body_type = "text";
  std::vector<EwsMailAttachment> attachments;
};

struct EwsMailList {
  std::vector<EwsMailSummary> messages;
  std::uint32_t offset = 0;
  bool has_more = false;
};

struct EwsMailSendRequest {
  std::vector<EwsMailRecipient> to;
  std::vector<EwsMailRecipient> cc;
  std::vector<EwsMailRecipient> bcc;
  std::string subject;
  std::string body;
  bool body_is_html = false;
};

struct EwsMailAttachmentData {
  std::string name;
  std::string content_type;
  std::string base64;
  std::size_t size = 0;
};

// Lists a page of messages from a mailbox folder, newest first. `offset` is measured from the
// newest end of the folder; `has_more` is set when the page was full.
[[nodiscard]] auto ListEwsMessages(const EwsConfig& config, EwsMailFolder folder,
                                   std::uint32_t offset, std::uint32_t limit, EwsMailList* messages,
                                   std::string* error) -> bool;

// Fetches one message with its body and attachment metadata. An unread message is marked read;
// if that update fails the message is still returned so reading is not blocked by a transient
// update error.
[[nodiscard]] auto GetEwsMessage(const EwsConfig& config, std::string_view item_id_token,
                                 EwsMailDetail* detail, std::string* error) -> bool;

// Sends a new message from the authenticated Exchange account and keeps a copy in Sent Items.
[[nodiscard]] auto SendEwsMessage(const EwsConfig& config, const EwsMailSendRequest& request,
                                  std::string* error) -> bool;

// Moves a message to the Exchange Deleted Items folder.
[[nodiscard]] auto DeleteEwsMessage(const EwsConfig& config, std::string_view item_id_token,
                                    std::string* error) -> bool;

// Downloads one file attachment. The returned content is base64-encoded as EWS returns it.
[[nodiscard]] auto DownloadEwsAttachment(const EwsConfig& config, std::string_view attachment_id,
                                         EwsMailAttachmentData* attachment, std::string* error)
    -> bool;

}  // namespace cppwiki::mail

#endif  // CPPWIKI_SRC_MAIL_EWS_MAILBOX_H_
