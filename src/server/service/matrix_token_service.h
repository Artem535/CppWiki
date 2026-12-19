#ifndef CPPWIKI_SRC_SERVER_SERVICE_MATRIX_TOKEN_SERVICE_H_
#define CPPWIKI_SRC_SERVER_SERVICE_MATRIX_TOKEN_SERVICE_H_

#include <cstdint>
#include <optional>
#include <string>
#include <userver/clients/http/client.hpp>

namespace cppwiki::server::service {

struct MatrixTokenConfig final {
  bool enabled = false;
  std::string mas_url;
  std::string admin_client_id;
  std::string admin_client_secret;
  std::string homeserver_url;
  std::string server_name;
  std::uint32_t token_expires_in_seconds = 0;
};

struct MatrixTokenResult final {
  std::string homeserver_url;
  std::string user_id;
  std::string device_id;
  std::string access_token;
  std::optional<std::string> expires_at;
  std::string session_id;
};

// Server-side token broker for Matrix (issue #282 follow-up). After the desktop has authenticated
// a user through Authentik, this service uses the MAS Admin API (client-credentials admin client)
// to provision the MAS user (if needed) and create a personal session acting as that user, then
// returns a Matrix access token. That lets the CppWiki login be the only interactive login: the
// desktop does not need a separate Matrix password or SSO round-trip. The MAS admin client
// credentials stay server-side.
class MatrixTokenService final {
 public:
  MatrixTokenService(userver::clients::http::Client& http_client, MatrixTokenConfig config);

  [[nodiscard]] auto IsConfigured() const -> bool;

  // `username` is the Authentik preferred_username, mapped to the MAS localpart by configuration.
  // `device_id` may be empty; the server then generates an allowed Matrix device id.
  [[nodiscard]] auto IssueToken(const std::string& username, const std::string& device_id) const
      -> MatrixTokenResult;

  // Revokes a personal session created by IssueToken, after checking that it acts on behalf of
  // the currently authenticated user.
  void RevokeToken(const std::string& username, const std::string& session_id) const;

 private:
  [[nodiscard]] auto GetAdminAccessToken() const -> std::string;
  [[nodiscard]] auto FindMasUserId(const std::string& admin_token,
                                   const std::string& username) const -> std::string;
  [[nodiscard]] auto CreateMasUser(const std::string& admin_token,
                                   const std::string& username) const -> std::string;

  userver::clients::http::Client& http_client_;
  MatrixTokenConfig config_;
};

}  // namespace cppwiki::server::service

#endif  // CPPWIKI_SRC_SERVER_SERVICE_MATRIX_TOKEN_SERVICE_H_
