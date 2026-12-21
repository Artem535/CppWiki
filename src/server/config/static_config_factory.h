#ifndef CPPWIKI_SRC_SERVER_CONFIG_STATIC_CONFIG_FACTORY_H_
#define CPPWIKI_SRC_SERVER_CONFIG_STATIC_CONFIG_FACTORY_H_

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace cppwiki::server::config {

struct ServerAuthConfig final {
  std::optional<std::string> issuer;
  std::optional<std::string> audience;
  std::optional<std::string> jwks_url;
};

struct ServerSyncConfig final {
  bool enabled{false};
  std::optional<std::string> gateway_url;
  std::optional<std::string> database_name;
  std::optional<std::string> admin_url;
  std::map<std::string, std::vector<std::string>> role_channels;
  std::map<std::string, std::vector<std::string>> group_channels;
};

struct ServerAiConfig final {
  bool enabled{false};
  std::optional<std::string> base_url;
  std::optional<std::string> api_key;
  std::optional<std::string> model;
  std::optional<std::uint32_t> timeout_seconds;
};

struct ServerMatrixConfig final {
  bool enabled{false};
  std::optional<std::string> mas_url;
  std::optional<std::string> admin_client_id;
  std::optional<std::string> admin_client_secret;
  std::optional<std::string> homeserver_url;
  std::optional<std::string> server_name;
  std::optional<std::uint32_t> token_expires_in_seconds;
};

struct ServerCallsConfig final {
  bool enabled{false};
  std::optional<std::string> token_backend_url;
  std::optional<std::string> account_bearer;
  std::optional<std::uint32_t> huddle_duration_minutes;
};

[[nodiscard]] auto MakeStaticConfigYaml(
    const std::string& host, std::uint16_t port, const std::string& log_level,
    const ServerAuthConfig& auth_config, const ServerSyncConfig& sync_config,
    const ServerAiConfig& ai_config, const ServerMatrixConfig& matrix_config,
    const ServerCallsConfig& calls_config, bool swagger_enabled) -> std::string;

}  // namespace cppwiki::server::config

#endif  // CPPWIKI_SRC_SERVER_CONFIG_STATIC_CONFIG_FACTORY_H_
