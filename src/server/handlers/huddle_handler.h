#ifndef CPPWIKI_SRC_SERVER_HANDLERS_HUDDLE_HANDLER_H_
#define CPPWIKI_SRC_SERVER_HANDLERS_HUDDLE_HANDLER_H_

#include <userver/server/handlers/http_handler_json_base.hpp>

#include "server/components/calls_config_component.h"

namespace cppwiki::server::handlers {

// Authenticated CppWiki endpoint that creates a Huddle meeting in the dedicated token-backend and
// returns its invitation URL. The service-account bearer and LiveKit issuer stay server-side.
class HuddleHandler final : public userver::server::handlers::HttpHandlerJsonBase {
 public:
  static constexpr std::string_view kName = "handler-huddle";

  HuddleHandler(const userver::components::ComponentConfig& config,
                const userver::components::ComponentContext& context);

  [[nodiscard]] auto HandleRequestJsonThrow(const userver::server::http::HttpRequest& request,
                                            const userver::formats::json::Value& request_body,
                                            userver::server::request::RequestContext& context) const
      -> userver::formats::json::Value override;

 private:
  service::HuddleService huddle_service_;
};

}  // namespace cppwiki::server::handlers

#endif  // CPPWIKI_SRC_SERVER_HANDLERS_HUDDLE_HANDLER_H_
