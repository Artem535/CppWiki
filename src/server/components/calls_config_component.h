#ifndef CPPWIKI_SRC_SERVER_COMPONENTS_CALLS_CONFIG_COMPONENT_H_
#define CPPWIKI_SRC_SERVER_COMPONENTS_CALLS_CONFIG_COMPONENT_H_

#include <string>
#include <userver/clients/http/client.hpp>
#include <userver/components/component_base.hpp>

#include "server/service/huddle_service.h"

namespace cppwiki::server::components {

// Server-side configuration for CppWiki Huddles. The token-backend account bearer and the
// LiveKit issuer stay server-side; desktop clients never receive the account credential.
class CallsConfigComponent final : public userver::components::ComponentBase {
 public:
  static constexpr std::string_view kName = "calls-config";

  CallsConfigComponent(const userver::components::ComponentConfig& config,
                       const userver::components::ComponentContext& context);

  [[nodiscard]] auto MakeService() const -> service::HuddleService;

  static auto GetStaticConfigSchema() -> userver::yaml_config::Schema;

 private:
  userver::clients::http::Client& http_client_;
  service::HuddleConfig config_;
};

}  // namespace cppwiki::server::components

#endif  // CPPWIKI_SRC_SERVER_COMPONENTS_CALLS_CONFIG_COMPONENT_H_
