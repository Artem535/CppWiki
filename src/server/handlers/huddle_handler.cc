#include "server/handlers/huddle_handler.h"

#include <spdlog/spdlog.h>

#include <exception>
#include <userver/components/component_context.hpp>

#include "server/dto/huddle_response.h"
#include "server/dto/json_adapter.h"
#include "server/dto/response_envelope.h"
#include "server/handlers/handler_utils.h"
#include "server/middleware/auth_checker_impl.h"

namespace cppwiki::server::handlers {

HuddleHandler::HuddleHandler(const userver::components::ComponentConfig& config,
                             const userver::components::ComponentContext& context)
    : HttpHandlerJsonBase(config, context),
      huddle_service_(context.FindComponent<components::CallsConfigComponent>().MakeService()) {}

auto HuddleHandler::HandleRequestJsonThrow(const userver::server::http::HttpRequest& request,
                                           const userver::formats::json::Value& /*request_body*/,
                                           userver::server::request::RequestContext& context) const
    -> userver::formats::json::Value {
  auto& response = request.GetHttpResponse();
  PrepareJsonResponse(request, "POST, OPTIONS");

  if (!huddle_service_.IsConfigured()) {
    response.SetStatus(userver::server::http::HttpStatus::kServiceUnavailable);
    return dto::MakeErrorEnvelopeJson(
        dto::kApiVersion,
        dto::ErrorDto{"huddle_not_configured", "Huddles are not configured on the server."});
  }

  const auto* principal =
      context.GetDataOptional<middleware::JwtPrincipal>(middleware::kJwtPrincipalContextKey);
  if (principal == nullptr) {
    response.SetStatus(userver::server::http::HttpStatus::kUnauthorized);
    return dto::MakeErrorEnvelopeJson(
        dto::kApiVersion, dto::ErrorDto{"unauthenticated", "Authenticated session is required."});
  }

  try {
    const auto result = huddle_service_.CreateHuddle();
    return dto::MakeSuccessEnvelopeJson(dto::kApiVersion,
                                        dto::HuddleResultDto{
                                            .meeting_ref = result.meeting_ref,
                                            .invitation_url = result.invitation_url,
                                            .scheduled_start = result.scheduled_start,
                                            .scheduled_end = result.scheduled_end,
                                        });
  } catch (const std::exception& exception) {
    spdlog::error("Huddle creation failed for {}: {}", principal->preferred_username,
                  exception.what());
    response.SetStatus(userver::server::http::HttpStatus::kBadGateway);
    return dto::MakeErrorEnvelopeJson(dto::kApiVersion,
                                      dto::ErrorDto{"huddle_failed", exception.what()});
  }
}

}  // namespace cppwiki::server::handlers
