#include "server/components/calls_config_component.h"

#include <userver/clients/http/component.hpp>
#include <userver/components/component_config.hpp>
#include <userver/components/component_context.hpp>
#include <userver/yaml_config/merge_schemas.hpp>

namespace cppwiki::server::components {

CallsConfigComponent::CallsConfigComponent(const userver::components::ComponentConfig& config,
                                           const userver::components::ComponentContext& context)
    : ComponentBase(config, context),
      http_client_(context.FindComponent<userver::components::HttpClient>().GetHttpClient()),
      config_(service::HuddleConfig{
          .enabled = config["enabled"].As<bool>(false),
          .token_backend_url = config["token_backend_url"].As<std::string>(""),
          .account_bearer = config["account_bearer"].As<std::string>(""),
          .duration_minutes = config["huddle_duration_minutes"].As<std::uint32_t>(60),
      }) {}

auto CallsConfigComponent::MakeService() const -> service::HuddleService {
  return service::HuddleService(http_client_, config_);
}

auto CallsConfigComponent::GetStaticConfigSchema() -> userver::yaml_config::Schema {
  return userver::yaml_config::MergeSchemas<userver::components::ComponentBase>(R"(
type: object
description: CppWiki Huddle calls configuration (token-backend account bearer stays server-side).
additionalProperties: false
properties:
    enabled:
        type: boolean
        description: Enables the Huddle endpoint.
    token_backend_url:
        type: string
        description: Base URL of the dedicated CppWiki token-backend (without /v1).
    account_bearer:
        type: string
        description: Token-backend service-account bearer; prefer the environment override.
    huddle_duration_minutes:
        type: integer
        description: Scheduled lifetime of a started Huddle meeting, in minutes.
)");
}

}  // namespace cppwiki::server::components
