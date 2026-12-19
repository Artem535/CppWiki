#include "server/service/matrix_token_service.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <string_view>
#include <userver/crypto/base64.hpp>
#include <userver/formats/json.hpp>
#include <userver/formats/json/serialize.hpp>
#include <userver/utils/boost_uuid4.hpp>

#include "server/service/http_status.h"

namespace cppwiki::server::service {

namespace {

constexpr std::string_view kAdminScope = "urn:mas:admin";
constexpr std::string_view kMatrixApiScope = "urn:matrix:client:api:*";
constexpr std::string_view kMatrixDeviceScopePrefix = "urn:matrix:client:device:";
constexpr std::string_view kHumanName = "CppWiki desktop";
constexpr auto kRequestTimeout = std::chrono::seconds(10);

auto PercentEncode(std::string_view value) -> std::string {
  std::string encoded;
  encoded.reserve(value.size());
  constexpr char kHex[] = "0123456789ABCDEF";
  for (const unsigned char ch : value) {
    if (std::isalnum(ch) != 0 || ch == '-' || ch == '_' || ch == '.' || ch == '~') {
      encoded.push_back(static_cast<char>(ch));
      continue;
    }
    encoded.push_back('%');
    encoded.push_back(kHex[(ch >> 4U) & 0x0FU]);
    encoded.push_back(kHex[ch & 0x0FU]);
  }
  return encoded;
}

auto TrimTrailingSlashes(std::string value) -> std::string {
  while (!value.empty() && value.back() == '/') {
    value.pop_back();
  }
  return value;
}

auto Lowercase(std::string_view value) -> std::string {
  std::string result(value);
  std::ranges::transform(result, result.begin(),
                         [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
  return result;
}

auto IsValidDeviceId(std::string_view device_id) -> bool {
  if (device_id.size() < 10) {
    return false;
  }
  return std::ranges::all_of(device_id,
                             [](unsigned char ch) { return std::isalnum(ch) != 0 || ch == '-'; });
}

auto MakeDeviceId() -> std::string {
  return "cppwiki-" + userver::utils::ToString(userver::utils::generators::GenerateBoostUuid());
}

template <typename Response>
auto IsSuccessful(const Response& response) -> bool {
  return IsSuccessfulHttpStatus(static_cast<int>(response->status_code()));
}

auto RequireAccessToken(const userver::formats::json::Value& json) -> std::string {
  const auto token = json["access_token"].As<std::string>("");
  if (token.empty()) {
    throw std::runtime_error("MAS token response did not contain an access token");
  }
  return token;
}

}  // namespace

MatrixTokenService::MatrixTokenService(userver::clients::http::Client& http_client,
                                       MatrixTokenConfig config)
    : http_client_(http_client), config_(std::move(config)) {
  config_.mas_url = TrimTrailingSlashes(std::move(config_.mas_url));
  config_.homeserver_url = TrimTrailingSlashes(std::move(config_.homeserver_url));
}

auto MatrixTokenService::IsConfigured() const -> bool {
  return config_.enabled && !config_.mas_url.empty() && !config_.admin_client_id.empty() &&
         !config_.admin_client_secret.empty() && !config_.homeserver_url.empty() &&
         !config_.server_name.empty();
}

auto MatrixTokenService::GetAdminAccessToken() const -> std::string {
  const auto credentials = config_.admin_client_id + ":" + config_.admin_client_secret;
  const auto response =
      http_client_.CreateRequest()
          .post(config_.mas_url + "/oauth2/token")
          .headers(
              {{"Content-Type", "application/x-www-form-urlencoded"},
               {"Authorization", "Basic " + userver::crypto::base64::Base64Encode(credentials)}})
          .data("grant_type=client_credentials&scope=" + PercentEncode(kAdminScope))
          .timeout(kRequestTimeout)
          .SetDestinationMetricName("mas-admin-token")
          .perform();
  if (!IsSuccessful(response)) {
    throw std::runtime_error("MAS token endpoint returned HTTP " +
                             std::to_string(static_cast<int>(response->status_code())));
  }
  return RequireAccessToken(userver::formats::json::FromString(response->body()));
}

auto MatrixTokenService::FindMasUserId(const std::string& admin_token,
                                       const std::string& username) const -> std::string {
  const auto response =
      http_client_.CreateRequest()
          .get(config_.mas_url + "/api/admin/v1/users?filter[search]=" + PercentEncode(username))
          .headers({{"Accept", "application/json"}, {"Authorization", "Bearer " + admin_token}})
          .timeout(kRequestTimeout)
          .SetDestinationMetricName("mas-admin-users")
          .perform();
  if (!IsSuccessful(response)) {
    throw std::runtime_error("MAS user lookup returned HTTP " +
                             std::to_string(static_cast<int>(response->status_code())));
  }

  const auto json = userver::formats::json::FromString(response->body());
  const auto& data = json["data"];
  if (!data.IsArray()) {
    throw std::runtime_error("MAS user lookup returned an unexpected response");
  }

  const auto wanted_lower = Lowercase(username);
  for (const auto& item : data) {
    const auto candidate = item["attributes"]["username"].As<std::string>("");
    if (candidate == username || Lowercase(candidate) == wanted_lower) {
      const auto id = item["id"].As<std::string>("");
      if (!id.empty()) {
        return id;
      }
    }
  }
  return {};
}

auto MatrixTokenService::CreateMasUser(const std::string& admin_token,
                                       const std::string& username) const -> std::string {
  userver::formats::json::ValueBuilder body;
  body["username"] = username;
  body["displayname"] = username;

  const auto response = http_client_.CreateRequest()
                            .post(config_.mas_url + "/api/admin/v1/users")
                            .headers({{"Content-Type", "application/json"},
                                      {"Accept", "application/json"},
                                      {"Authorization", "Bearer " + admin_token}})
                            .data(userver::formats::json::ToString(body.ExtractValue()))
                            .timeout(kRequestTimeout)
                            .SetDestinationMetricName("mas-admin-user-create")
                            .perform();
  const auto status_code = static_cast<int>(response->status_code());
  if (status_code == 409) {
    // Another request created the user between our lookup and this POST.
    const auto existing_user_id = FindMasUserId(admin_token, username);
    if (!existing_user_id.empty()) {
      return existing_user_id;
    }
    throw std::runtime_error("MAS user already exists but could not be looked up");
  }
  if (!IsSuccessful(response)) {
    throw std::runtime_error("MAS user creation returned HTTP " + std::to_string(status_code));
  }

  const auto json = userver::formats::json::FromString(response->body());
  const auto id = json["data"]["id"].As<std::string>("");
  if (id.empty()) {
    throw std::runtime_error("MAS user creation response did not contain a user id");
  }
  return id;
}

auto MatrixTokenService::IssueToken(const std::string& username, const std::string& device_id) const
    -> MatrixTokenResult {
  if (!IsConfigured()) {
    throw std::runtime_error("Matrix token broker is not configured");
  }
  if (username.empty()) {
    throw std::invalid_argument("Authentik preferred_username is required to issue Matrix token");
  }

  const std::string device = device_id.empty() ? MakeDeviceId() : device_id;
  if (!IsValidDeviceId(device)) {
    throw std::invalid_argument(
        "deviceId must be at least 10 characters of ASCII letters, digits or '-'");
  }

  const auto admin_token = GetAdminAccessToken();
  auto mas_user_id = FindMasUserId(admin_token, username);
  if (mas_user_id.empty()) {
    mas_user_id = CreateMasUser(admin_token, username);
  }

  userver::formats::json::ValueBuilder body;
  body["actor_user_id"] = mas_user_id;
  body["human_name"] = std::string(kHumanName);
  body["scope"] =
      std::string(kMatrixApiScope) + " " + std::string(kMatrixDeviceScopePrefix) + device;
  if (config_.token_expires_in_seconds > 0) {
    body["expires_in"] = config_.token_expires_in_seconds;
  }

  const auto response = http_client_.CreateRequest()
                            .post(config_.mas_url + "/api/admin/v1/personal-sessions")
                            .headers({{"Content-Type", "application/json"},
                                      {"Accept", "application/json"},
                                      {"Authorization", "Bearer " + admin_token}})
                            .data(userver::formats::json::ToString(body.ExtractValue()))
                            .timeout(kRequestTimeout)
                            .SetDestinationMetricName("mas-admin-personal-session")
                            .perform();
  if (!IsSuccessful(response)) {
    throw std::runtime_error("MAS personal-session request returned HTTP " +
                             std::to_string(static_cast<int>(response->status_code())));
  }

  const auto json = userver::formats::json::FromString(response->body());
  const auto& data = json["data"];
  const auto& attributes = data["attributes"];
  const auto access_token = attributes["access_token"].As<std::string>("");
  if (access_token.empty()) {
    throw std::runtime_error("MAS personal-session response did not contain an access token");
  }
  const auto session_id = data["id"].As<std::string>("");
  if (session_id.empty()) {
    throw std::runtime_error("MAS personal-session response did not contain a session id");
  }

  MatrixTokenResult result;
  result.homeserver_url = config_.homeserver_url;
  result.user_id = "@" + username + ":" + config_.server_name;
  result.device_id = device;
  result.access_token = access_token;
  result.session_id = session_id;
  const auto expires_at = attributes["expires_at"];
  if (!expires_at.IsMissing() && expires_at.IsString()) {
    result.expires_at = expires_at.As<std::string>();
  }
  return result;
}

void MatrixTokenService::RevokeToken(const std::string& username,
                                     const std::string& session_id) const {
  if (!IsConfigured()) {
    throw std::runtime_error("Matrix token broker is not configured");
  }
  if (username.empty() || session_id.empty()) {
    throw std::invalid_argument("Authenticated username and sessionId are required");
  }

  const auto admin_token = GetAdminAccessToken();
  const auto mas_user_id = FindMasUserId(admin_token, username);
  if (mas_user_id.empty()) {
    throw std::runtime_error("No MAS user matches Authentik username '" + username + "'");
  }

  const auto session_url =
      config_.mas_url + "/api/admin/v1/personal-sessions/" + PercentEncode(session_id);
  const auto session_response =
      http_client_.CreateRequest()
          .get(session_url)
          .headers({{"Accept", "application/json"}, {"Authorization", "Bearer " + admin_token}})
          .timeout(kRequestTimeout)
          .SetDestinationMetricName("mas-admin-personal-session-get")
          .perform();
  if (!IsSuccessful(session_response)) {
    throw std::runtime_error("MAS personal-session lookup returned HTTP " +
                             std::to_string(static_cast<int>(session_response->status_code())));
  }
  const auto session_json = userver::formats::json::FromString(session_response->body());
  const auto actor_user_id =
      session_json["data"]["attributes"]["actor_user_id"].As<std::string>("");
  if (actor_user_id != mas_user_id) {
    throw std::runtime_error("MAS personal session does not belong to the authenticated user");
  }

  const auto response =
      http_client_.CreateRequest()
          .post(session_url + "/revoke")
          .headers({{"Accept", "application/json"}, {"Authorization", "Bearer " + admin_token}})
          .timeout(kRequestTimeout)
          .SetDestinationMetricName("mas-admin-personal-session-revoke")
          .perform();
  if (!IsSuccessful(response)) {
    throw std::runtime_error("MAS personal-session revoke returned HTTP " +
                             std::to_string(static_cast<int>(response->status_code())));
  }
}

}  // namespace cppwiki::server::service
