#include "server/handlers/matrix_token_handler.h"

#include <spdlog/spdlog.h>

#include <stdexcept>
#include <userver/components/component_context.hpp>

#include "server/dto/json_adapter.h"
#include "server/dto/matrix_token_response.h"
#include "server/dto/response_envelope.h"
#include "server/handlers/handler_utils.h"
#include "server/middleware/auth_checker_impl.h"

namespace cppwiki::server::handlers {

MatrixTokenHandler::MatrixTokenHandler(const userver::components::ComponentConfig& config,
                                       const userver::components::ComponentContext& context)
    : HttpHandlerJsonBase(config, context),
      matrix_token_service_(
          context.FindComponent<components::MatrixConfigComponent>().MakeService()) {}

auto MatrixTokenHandler::HandleRequestJsonThrow(
    const userver::server::http::HttpRequest& request,
    const userver::formats::json::Value& request_body,
    userver::server::request::RequestContext& context) const -> userver::formats::json::Value {
  auto& response = request.GetHttpResponse();
  PrepareJsonResponse(request, "POST, OPTIONS");

  if (!matrix_token_service_.IsConfigured()) {
    response.SetStatus(userver::server::http::HttpStatus::kServiceUnavailable);
    return dto::MakeErrorEnvelopeJson(
        dto::kApiVersion,
        dto::ErrorDto{"matrix_token_broker_not_configured",
                      "The Matrix token broker is not configured on the server."});
  }

  const auto* principal =
      context.GetDataOptional<middleware::JwtPrincipal>(middleware::kJwtPrincipalContextKey);
  if (principal == nullptr) {
    response.SetStatus(userver::server::http::HttpStatus::kUnauthorized);
    return dto::MakeErrorEnvelopeJson(
        dto::kApiVersion, dto::ErrorDto{"unauthenticated", "Authenticated session is required."});
  }

  const auto parsed = dto::ParseJsonBody<dto::MatrixTokenRequestDto>(request_body);
  if (!parsed) {
    response.SetStatus(userver::server::http::HttpStatus::kBadRequest);
    return dto::MakeErrorEnvelopeJson(
        dto::kApiVersion, dto::ErrorDto{"invalid_request", "Expected JSON body with deviceId."});
  }

  try {
    const auto result =
        matrix_token_service_.IssueToken(principal->preferred_username, parsed->device_id.get());
    return dto::MakeSuccessEnvelopeJson(dto::kApiVersion,
                                        dto::MatrixTokenResultDto{
                                            .homeserver_url = result.homeserver_url,
                                            .user_id = result.user_id,
                                            .device_id = result.device_id,
                                            .access_token = result.access_token,
                                            .expires_at = result.expires_at,
                                            .session_id = result.session_id,
                                        });
  } catch (const std::invalid_argument& exception) {
    response.SetStatus(userver::server::http::HttpStatus::kBadRequest);
    return dto::MakeErrorEnvelopeJson(dto::kApiVersion,
                                      dto::ErrorDto{"invalid_request", exception.what()});
  } catch (const std::exception& exception) {
    spdlog::error("Matrix token broker failed: {}", exception.what());
    response.SetStatus(userver::server::http::HttpStatus::kBadGateway);
    return dto::MakeErrorEnvelopeJson(dto::kApiVersion,
                                      dto::ErrorDto{"matrix_token_failed", exception.what()});
  }
}

MatrixTokenRevokeHandler::MatrixTokenRevokeHandler(
    const userver::components::ComponentConfig& config,
    const userver::components::ComponentContext& context)
    : HttpHandlerJsonBase(config, context),
      matrix_token_service_(
          context.FindComponent<components::MatrixConfigComponent>().MakeService()) {}

auto MatrixTokenRevokeHandler::HandleRequestJsonThrow(
    const userver::server::http::HttpRequest& request,
    const userver::formats::json::Value& request_body,
    userver::server::request::RequestContext& context) const -> userver::formats::json::Value {
  auto& response = request.GetHttpResponse();
  PrepareJsonResponse(request, "POST, OPTIONS");

  if (!matrix_token_service_.IsConfigured()) {
    response.SetStatus(userver::server::http::HttpStatus::kServiceUnavailable);
    return dto::MakeErrorEnvelopeJson(
        dto::kApiVersion,
        dto::ErrorDto{"matrix_token_broker_not_configured",
                      "The Matrix token broker is not configured on the server."});
  }

  const auto* principal =
      context.GetDataOptional<middleware::JwtPrincipal>(middleware::kJwtPrincipalContextKey);
  if (principal == nullptr) {
    response.SetStatus(userver::server::http::HttpStatus::kUnauthorized);
    return dto::MakeErrorEnvelopeJson(
        dto::kApiVersion, dto::ErrorDto{"unauthenticated", "Authenticated session is required."});
  }

  const auto parsed = dto::ParseJsonBody<dto::MatrixTokenRevokeRequestDto>(request_body);
  if (!parsed || parsed->session_id.get().empty()) {
    response.SetStatus(userver::server::http::HttpStatus::kBadRequest);
    return dto::MakeErrorEnvelopeJson(
        dto::kApiVersion, dto::ErrorDto{"invalid_request", "Expected JSON body with sessionId."});
  }

  try {
    matrix_token_service_.RevokeToken(principal->preferred_username, parsed->session_id.get());
    return dto::MakeSuccessEnvelopeJson(dto::kApiVersion, dto::MatrixTokenRevokeResultDto{});
  } catch (const std::invalid_argument& exception) {
    response.SetStatus(userver::server::http::HttpStatus::kBadRequest);
    return dto::MakeErrorEnvelopeJson(dto::kApiVersion,
                                      dto::ErrorDto{"invalid_request", exception.what()});
  } catch (const std::exception& exception) {
    spdlog::error("Matrix token revoke failed: {}", exception.what());
    response.SetStatus(userver::server::http::HttpStatus::kBadGateway);
    return dto::MakeErrorEnvelopeJson(
        dto::kApiVersion, dto::ErrorDto{"matrix_token_revoke_failed", exception.what()});
  }
}

}  // namespace cppwiki::server::handlers
