#ifndef CPPWIKI_SRC_SERVER_COMPONENTS_MATRIX_CONFIG_COMPONENT_H_
#define CPPWIKI_SRC_SERVER_COMPONENTS_MATRIX_CONFIG_COMPONENT_H_

#include <string>
#include <userver/clients/http/client.hpp>
#include <userver/components/component_base.hpp>

#include "server/service/matrix_token_service.h"

namespace cppwiki::server::components {

// Configuration for the server-side Matrix token broker (issue #282). The MAS admin client
// secret is server-side only; desktop clients never receive it.
class MatrixConfigComponent final : public userver::components::ComponentBase {
 public:
  static constexpr std::string_view kName = "matrix-config";

  MatrixConfigComponent(const userver::components::ComponentConfig& config,
                        const userver::components::ComponentContext& context);

  [[nodiscard]] auto MakeService() const -> service::MatrixTokenService;

  static auto GetStaticConfigSchema() -> userver::yaml_config::Schema;

 private:
  userver::clients::http::Client& http_client_;
  service::MatrixTokenConfig config_;
};

}  // namespace cppwiki::server::components

#endif  // CPPWIKI_SRC_SERVER_COMPONENTS_MATRIX_CONFIG_COMPONENT_H_
