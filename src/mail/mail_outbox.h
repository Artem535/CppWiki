#ifndef CPPWIKI_SRC_MAIL_MAIL_OUTBOX_H_
#define CPPWIKI_SRC_MAIL_MAIL_OUTBOX_H_

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "mail/mail_invitation.h"

namespace cppwiki::mail {

struct MailOutboxEntry {
  std::string id;
  MailInvitation invitation;
  std::string status;
  std::string error;
  std::string created_at;
  std::string updated_at;
};

// JSON-file outbox stored in the mail plugin's private data directory. It is intentionally
// provider-neutral: the upcoming EWS adapter will consume queued entries and update their
// status through this same API.
class MailOutbox final {
 public:
  explicit MailOutbox(std::filesystem::path path);

  [[nodiscard]] auto Path() const -> const std::filesystem::path&;
  [[nodiscard]] auto Load(std::string* error = nullptr) const -> std::vector<MailOutboxEntry>;
  [[nodiscard]] auto Queue(const MailInvitation& invitation, std::string* error = nullptr)
      -> std::optional<std::string>;
  auto Remove(std::string_view id, std::string* error = nullptr) -> bool;
  auto UpdateStatus(std::string_view id, std::string_view status, std::string_view error,
                    std::string* out_error = nullptr) -> bool;

 private:
  std::filesystem::path path_;
};

}  // namespace cppwiki::mail

#endif  // CPPWIKI_SRC_MAIL_MAIL_OUTBOX_H_
