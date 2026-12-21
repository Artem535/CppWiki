#include <spdlog/spdlog.h>

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <rfl/json/write.hpp>
#include <string>
#include <string_view>

#include "core/constants.h"
#include "server/config/runtime_config.h"
#include "server/dto/matrix_token_response.h"
#include "server/service/http_status.h"

namespace {

auto Require(bool condition, std::string_view message) -> void {
  if (!condition) {
    spdlog::error("FAIL: {}", message);
    std::exit(EXIT_FAILURE);
  }
}

auto TestDefaultRuntimeConfig() -> void {
  const auto config = cppwiki::server::config::RuntimeConfig::FromDefaults();
  Require(config.Host() == cppwiki::constants::kDefaultServerBindHost,
          "default bind host should come from constants");
  Require(config.Port() == cppwiki::constants::kDefaultServerPort,
          "default port should come from constants");
  Require(config.LogLevel() == cppwiki::constants::kDefaultServerLogLevel,
          "default log level should come from constants");
}

auto TestRuntimeConfigFromYaml() -> void {
  const auto config_path =
      std::filesystem::temp_directory_path() / "cppwiki_runtime_config_test.yaml";
  {
    std::ofstream output(config_path);
    Require(output.good(), "temporary yaml config file should be writable");
    output << R"(bind_host: "0.0.0.0"
port: 9091
log_level: WARN # reflect-cpp should ignore this comment and we normalize the value
auth:
  issuer: "http://localhost:9000/application/o/cpp-wiki/"
  audience: "cppwiki-desktop"
  jwks_url: "http://localhost:9000/application/o/cpp-wiki/jwks/"
)";
  }

  std::string config_arg = config_path.string();
  char app_name[] = "cppwiki-server";
  char config_flag[] = "--config";
  char* argv[] = {app_name, config_flag, config_arg.data()};

  const auto cfg = cppwiki::server::config::RuntimeConfig::FromCli(3, argv);
  Require(cfg.Host() == "0.0.0.0", "yaml bind host should be applied");
  Require(cfg.Port() == 9091, "yaml port should be applied");
  Require(cfg.LogLevel() == "warn", "yaml log level should be applied");
  Require(cfg.auth_issuer ==
              std::optional<std::string>{"http://localhost:9000/application/o/cpp-wiki/"},
          "yaml auth issuer should be applied");
  Require(cfg.auth_audience == std::optional<std::string>{"cppwiki-desktop"},
          "yaml auth audience should be applied");
  Require(cfg.auth_jwks_url ==
              std::optional<std::string>{"http://localhost:9000/application/o/cpp-wiki/jwks/"},
          "yaml auth jwks url should be applied");

  std::filesystem::remove(config_path);
}

auto TestRuntimeConfigOverrides() -> void {
  cppwiki::server::config::RuntimeConfig cfg =
      cppwiki::server::config::RuntimeConfig::FromDefaults();
  cfg.bind_host = "0.0.0.0";
  cfg.port = 9090;
  cfg.log_level = "debug";

  Require(cfg.Host() == "0.0.0.0", "bind host override should be applied");
  Require(cfg.Port() == 9090, "port override should be applied");
  Require(cfg.LogLevel() == "debug", "log level override should be applied");
}

auto TestRuntimeConfigAiSectionFromYaml() -> void {
  const auto config_path =
      std::filesystem::temp_directory_path() / "cppwiki_runtime_config_ai_test.yaml";
  {
    std::ofstream output(config_path);
    Require(output.good(), "temporary yaml config file should be writable");
    output << R"(bind_host: "0.0.0.0"
port: 9092
log_level: info
ai:
  enabled: true
  base_url: "https://example.test/v1/chat/completions"
  api_key: "test-key"
  model: "test-model"
)";
  }

  std::string config_arg = config_path.string();
  char app_name[] = "cppwiki-server";
  char config_flag[] = "--config";
  char* argv[] = {app_name, config_flag, config_arg.data()};

  const auto cfg = cppwiki::server::config::RuntimeConfig::FromCli(3, argv);
  Require(cfg.ai_enabled, "yaml ai.enabled should be applied");
  Require(cfg.ai_base_url == std::optional<std::string>{"https://example.test/v1/chat/completions"},
          "yaml ai.base_url should be applied");
  Require(cfg.ai_api_key == std::optional<std::string>{"test-key"},
          "yaml ai.api_key should be applied");
  Require(cfg.ai_model == std::optional<std::string>{"test-model"},
          "yaml ai.model should be applied");

  const auto yaml = cfg.ToStaticConfigYaml();
  Require(yaml.find("ai-config:") != std::string::npos,
          "static config must contain ai-config component");
  Require(yaml.find("handler-ai-chat:") != std::string::npos,
          "static config must contain the ai chat handler");
  Require(yaml.find("path: /api/v1/ai/chat") != std::string::npos,
          "static config must contain the ai chat handler path");

  std::filesystem::remove(config_path);
}

auto TestRuntimeConfigMatrixSectionFromYaml() -> void {
  const auto config_path =
      std::filesystem::temp_directory_path() / "cppwiki_runtime_config_matrix_test.yaml";
  {
    std::ofstream output(config_path);
    Require(output.good(), "temporary yaml config file should be writable");
    output << R"(bind_host: "127.0.0.1"
port: 9093
log_level: info
matrix:
  enabled: true
  mas_url: "https://mas.example.test"
  admin_client_id: "client-id"
  admin_client_secret: "client-secret"
  homeserver_url: "https://matrix.example.test"
  server_name: "example.test"
  token_expires_in_seconds: 1800
calls:
  enabled: true
  token_backend_url: "http://127.0.0.1:8091"
  account_bearer: "test-service-account"
  huddle_duration_minutes: 45
)";
  }

  std::string config_arg = config_path.string();
  char app_name[] = "cppwiki-server";
  char config_flag[] = "--config";
  char* argv[] = {app_name, config_flag, config_arg.data()};

  const auto cfg = cppwiki::server::config::RuntimeConfig::FromCli(3, argv);
  Require(cfg.matrix_enabled, "yaml matrix.enabled should be applied");
  Require(cfg.matrix_mas_url == std::optional<std::string>{"https://mas.example.test"},
          "yaml matrix.mas_url should be applied");
  Require(cfg.matrix_admin_client_id == std::optional<std::string>{"client-id"},
          "yaml matrix.admin_client_id should be applied");
  Require(cfg.matrix_admin_client_secret == std::optional<std::string>{"client-secret"},
          "yaml matrix.admin_client_secret should be applied");
  Require(cfg.matrix_homeserver_url == std::optional<std::string>{"https://matrix.example.test"},
          "yaml matrix.homeserver_url should be applied");
  Require(cfg.matrix_server_name == std::optional<std::string>{"example.test"},
          "yaml matrix.server_name should be applied");
  Require(cfg.matrix_token_expires_in_seconds == std::optional<std::uint32_t>{1800},
          "yaml matrix.token_expires_in_seconds should be applied");
  Require(cfg.calls_enabled, "yaml calls.enabled should be applied");
  Require(cfg.calls_token_backend_url == std::optional<std::string>{"http://127.0.0.1:8091"},
          "yaml calls.token_backend_url should be applied");
  Require(cfg.calls_account_bearer == std::optional<std::string>{"test-service-account"},
          "yaml calls.account_bearer should be applied");
  Require(cfg.calls_huddle_duration_minutes == std::optional<std::uint32_t>{45},
          "yaml calls.huddle_duration_minutes should be applied");

  const auto yaml = cfg.ToStaticConfigYaml();
  Require(yaml.find("matrix-config:") != std::string::npos,
          "static config must contain matrix-config component");
  Require(yaml.find("handler-matrix-token:") != std::string::npos,
          "static config must contain the matrix token handler");
  Require(yaml.find("path: /api/v1/chat/matrix-token") != std::string::npos,
          "static config must contain the matrix token handler path");
  Require(yaml.find("handler-matrix-token-revoke:") != std::string::npos,
          "static config must contain the matrix token revoke handler");
  Require(yaml.find("path: /api/v1/chat/matrix-token/revoke") != std::string::npos,
          "static config must contain the matrix token revoke path");
  Require(yaml.find("handler-huddle:") != std::string::npos,
          "static config must contain the huddle handler");
  Require(yaml.find("path: /api/v1/chat/huddle") != std::string::npos,
          "static config must contain the huddle handler path");
  Require(yaml.find("calls-config:") != std::string::npos,
          "static config must contain the calls config component");

  std::filesystem::remove(config_path);
}

auto TestMatrixTokenResultDtoIncludesSessionId() -> void {
  const cppwiki::server::dto::MatrixTokenResultDto result{
      "https://matrix.example.test",
      "@alice:example.test",
      "cppwiki-device-1",
      "dummy",
      std::optional<std::string>{"2026-12-19T12:00:00Z"},
      "mas-session-123",
  };
  const auto json_string = rfl::json::write(result);

  Require(json_string.find("\"sessionId\":\"mas-session-123\"") != std::string::npos,
          "matrix token result must expose the MAS personal session id");
  Require(
      json_string.find("\"homeserverUrl\":\"https://matrix.example.test\"") != std::string::npos,
      "matrix token result must expose the homeserver url");
}

auto TestMatrixBrokerAcceptsCreatedAndNoContent() -> void {
  using cppwiki::server::service::IsSuccessfulHttpStatus;

  Require(IsSuccessfulHttpStatus(200), "200 OK must be treated as success");
  Require(IsSuccessfulHttpStatus(201),
          "201 Created must be treated as success (MAS creates personal sessions this way)");
  Require(IsSuccessfulHttpStatus(204),
          "204 No Content must be treated as success (MAS may revoke personal sessions this way)");
  Require(!IsSuccessfulHttpStatus(199), "non-2xx statuses must not be treated as success");
  Require(!IsSuccessfulHttpStatus(300), "redirects must not be treated as success");
  Require(!IsSuccessfulHttpStatus(401), "401 must not be treated as success");
}

auto TestStaticConfigGeneration() -> void {
  cppwiki::server::config::RuntimeConfig cfg =
      cppwiki::server::config::RuntimeConfig::FromDefaults();
  cfg.bind_host = "127.0.0.1";
  cfg.port = 8081;
  cfg.log_level = "info";
  cfg.auth_issuer = "http://localhost:9000/application/o/cpp-wiki/";
  cfg.auth_audience = "cppwiki-desktop";
  cfg.auth_jwks_url = "http://localhost:9000/application/o/cpp-wiki/jwks/";

  const auto yaml = cfg.ToStaticConfigYaml();
  Require(!yaml.empty(), "static config YAML must not be empty");
  Require(yaml.find("components_manager:") != std::string::npos,
          "static config must contain components_manager");
  Require(yaml.find("listener:") != std::string::npos, "static config must contain listener");
  Require(yaml.find("port: 8081") != std::string::npos,
          "static config must contain configured port");
  Require(yaml.find("http-client:") != std::string::npos,
          "static config must include http-client component");
  Require(yaml.find("issuer: http://localhost:9000/application/o/cpp-wiki/") != std::string::npos,
          "static config must contain jwt issuer");
  Require(yaml.find("audience: cppwiki-desktop") != std::string::npos,
          "static config must contain jwt audience");
  Require(yaml.find("handler-openapi:") == std::string::npos,
          "static config must not contain openapi handler when swagger is disabled");
  Require(yaml.find("handler-swagger-ui:") == std::string::npos,
          "static config must not contain swagger ui handler when swagger is disabled");
  Require(yaml.find("handler-admin-sync:") != std::string::npos,
          "static config must contain admin sync handler");
  Require(yaml.find("path: /api/v1/admin/sync") != std::string::npos,
          "static config must contain admin sync path");
  Require(yaml.find("\n        default\n") == std::string::npos,
          "static config must not contain malformed logger entries");

  cfg.swagger = true;
  const auto swagger_yaml = cfg.ToStaticConfigYaml();
  Require(swagger_yaml.find("handler-openapi:") != std::string::npos,
          "static config must contain openapi handler when swagger is enabled");
  Require(swagger_yaml.find("handler-swagger-ui:") != std::string::npos,
          "static config must contain swagger ui handler when swagger is enabled");
}

}  // namespace

auto main() -> int {
  TestDefaultRuntimeConfig();
  TestRuntimeConfigFromYaml();
  TestRuntimeConfigOverrides();
  TestRuntimeConfigAiSectionFromYaml();
  TestRuntimeConfigMatrixSectionFromYaml();
  TestMatrixTokenResultDtoIncludesSessionId();
  TestMatrixBrokerAcceptsCreatedAndNoContent();
  TestStaticConfigGeneration();

  spdlog::info("cppwiki_server_config_tests passed");
  return EXIT_SUCCESS;
}
