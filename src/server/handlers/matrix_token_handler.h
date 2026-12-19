#ifndef CPPWIKI_SRC_SERVER_HANDLERS_MATRIX_TOKEN_HANDLER_H_
#define CPPWIKI_SRC_SERVER_HANDLERS_MATRIX_TOKEN_HANDLER_H_

#include <userver/server/handlers/http_handler_json_base.hpp>

#include "server/components/matrix_config_component.h"

namespace cppwiki::server::handlers {

// Authenticated CppWiki endpoint that turns the current Authentik session into a Matrix access
// token via the MAS Admin API. See src/server/service/matrix_token_service.h.
class MatrixTokenHandler final : public userver::server::handlers::HttpHandlerJsonBase {
 public:
  static constexpr std::string_view kName = "handler-matrix-token";

  MatrixTokenHandler(const userver::components::ComponentConfig& config,
                     const userver::components::ComponentContext& context);

  [[nodiscard]] auto HandleRequestJsonThrow(const userver::server::http::HttpRequest& request,
                                            const userver::formats::json::Value& request_body,
                                            userver::server::request::RequestContext& context) const
      -> userver::formats::json::Value override;

 private:
  service::MatrixTokenService matrix_token_service_;
};

// Revokes a personal session created by MatrixTokenHandler (used when the CppWiki session signs
// out). The session is checked to belong to the authenticated MAS user before revocation.
class MatrixTokenRevokeHandler final : public userver::server::handlers::HttpHandlerJsonBase {
 public:
  static constexpr std::string_view kName = "handler-matrix-token-revoke";

  MatrixTokenRevokeHandler(const userver::components::ComponentConfig& config,
                           const userver::components::ComponentContext& context);

  [[nodiscard]] auto HandleRequestJsonThrow(const userver::server::http::HttpRequest& request,
                                            const userver::formats::json::Value& request_body,
                                            userver::server::request::RequestContext& context) const
      -> userver::formats::json::Value override;

 private:
  service::MatrixTokenService matrix_token_service_;
};

}  // namespace cppwiki::server::handlers

#endif  // CPPWIKI_SRC_SERVER_HANDLERS_MATRIX_TOKEN_HANDLER_H_
