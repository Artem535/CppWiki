#include "server/components/matrix_config_component.h"

#include <userver/clients/http/component.hpp>
#include <userver/components/component_config.hpp>
#include <userver/components/component_context.hpp>
#include <userver/yaml_config/merge_schemas.hpp>

namespace cppwiki::server::components {

MatrixConfigComponent::MatrixConfigComponent(const userver::components::ComponentConfig& config,
                                             const userver::components::ComponentContext& context)
    : ComponentBase(config, context),
      http_client_(context.FindComponent<userver::components::HttpClient>().GetHttpClient()),
      config_(service::MatrixTokenConfig{
          .enabled = config["enabled"].As<bool>(false),
          .mas_url = config["mas_url"].As<std::string>(""),
          .admin_client_id = config["admin_client_id"].As<std::string>(""),
          .admin_client_secret = config["admin_client_secret"].As<std::string>(""),
          .homeserver_url = config["homeserver_url"].As<std::string>(""),
          .server_name = config["server_name"].As<std::string>(""),
          .token_expires_in_seconds = config["token_expires_in_seconds"].As<std::uint32_t>(0),
      }) {}

auto MatrixConfigComponent::MakeService() const -> service::MatrixTokenService {
  return service::MatrixTokenService(http_client_, config_);
}

auto MatrixConfigComponent::GetStaticConfigSchema() -> userver::yaml_config::Schema {
  return userver::yaml_config::MergeSchemas<userver::components::ComponentBase>(R"(
type: object
description: Matrix token broker configuration (MAS admin client credentials stay server-side).
additionalProperties: false
properties:
    enabled:
        type: boolean
        description: Enables the Matrix token broker endpoint.
    mas_url:
        type: string
        description: Matrix Authentication Service base URL (token + admin API endpoints).
    admin_client_id:
        type: string
        description: Static MAS OAuth2 client id allowed to use the MAS Admin API.
    admin_client_secret:
        type: string
        description: Static MAS OAuth2 client secret; prefer the environment override.
    homeserver_url:
        type: string
        description: Matrix homeserver base URL returned to the desktop client.
    server_name:
        type: string
        description: Matrix server name used to build the user MXID.
    token_expires_in_seconds:
        type: integer
        description: Optional personal session token lifetime, in seconds; 0 means no expiry.
)");
}

}  // namespace cppwiki::server::components
