#ifndef CPPWIKI_SRC_AUTH_KEYCHAIN_CREDENTIALS_H_
#define CPPWIKI_SRC_AUTH_KEYCHAIN_CREDENTIALS_H_

#include <QString>
#include <optional>
#include <string>
#include <string_view>

#include "plugins/api/services.h"

namespace cppwiki::auth {

// OS-keychain-backed implementation of the plugin Credentials facade plus explicit Save/Clear
// methods for the settings dialog. Acquire/Save/Clear are synchronous and must be called from a
// thread with a Qt event loop; a missing entry is not an error. Credential material is never
// logged or placed in QSettings.
class KeychainCredentials final : public plugins::ICredentials {
 public:
  explicit KeychainCredentials(QString service_name);
  KeychainCredentials(const KeychainCredentials&) = delete;
  auto operator=(const KeychainCredentials&) -> KeychainCredentials& = delete;
  ~KeychainCredentials() override = default;

  auto Acquire(std::string_view credential_id) -> std::optional<std::string> override;
  [[nodiscard]] auto Save(std::string_view credential_id, std::string_view secret) -> bool;
  [[nodiscard]] auto Clear(std::string_view credential_id) -> bool;

 private:
  [[nodiscard]] auto StorageKey(std::string_view credential_id) const -> QString;

  QString service_name_;
};

}  // namespace cppwiki::auth

#endif  // CPPWIKI_SRC_AUTH_KEYCHAIN_CREDENTIALS_H_
