#include "server/service/huddle_service.h"

#include <array>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <stdexcept>
#include <string>
#include <userver/formats/json.hpp>
#include <userver/formats/json/serialize.hpp>
#include <utility>

#include "server/service/http_status.h"

namespace cppwiki::server::service {

namespace {

constexpr auto kRequestTimeout = std::chrono::seconds(10);
constexpr const char* kHuddleProvider = "livekit";

auto TrimTrailingSlashes(std::string value) -> std::string {
  while (!value.empty() && value.back() == '/') {
    value.pop_back();
  }
  return value;
}

auto FormatUtc(std::chrono::system_clock::time_point time) -> std::string {
  const std::time_t value = std::chrono::system_clock::to_time_t(time);
  std::tm utc{};
  gmtime_r(&value, &utc);
  std::array<char, 32> buffer{};
  std::strftime(buffer.data(), buffer.size(), "%Y-%m-%dT%H:%M:%SZ", &utc);
  return std::string(buffer.data());
}

}  // namespace

HuddleService::HuddleService(userver::clients::http::Client& http_client, HuddleConfig config)
    : http_client_(http_client), config_(std::move(config)) {
  config_.token_backend_url = TrimTrailingSlashes(std::move(config_.token_backend_url));
}

auto HuddleService::IsConfigured() const -> bool {
  return config_.enabled && !config_.token_backend_url.empty() && !config_.account_bearer.empty() &&
         config_.duration_minutes > 0;
}

auto HuddleService::CreateHuddle() const -> HuddleResult {
  if (!IsConfigured()) {
    throw std::runtime_error("Huddle service is not configured");
  }

  const auto start = std::chrono::system_clock::now();
  const auto end = start + std::chrono::minutes(config_.duration_minutes);
  const auto scheduled_start = FormatUtc(start);
  const auto scheduled_end = FormatUtc(end);

  userver::formats::json::ValueBuilder body;
  body["scheduledStart"] = scheduled_start;
  body["scheduledEnd"] = scheduled_end;
  body["provider"] = std::string(kHuddleProvider);

  const auto response = http_client_.CreateRequest()
                            .post(config_.token_backend_url + "/v1/meetings")
                            .headers({{"Content-Type", "application/json"},
                                      {"Accept", "application/json"},
                                      {"Authorization", "Bearer " + config_.account_bearer}})
                            .data(userver::formats::json::ToString(body.ExtractValue()))
                            .timeout(kRequestTimeout)
                            .SetDestinationMetricName("cppwiki-huddle-create")
                            .perform();
  const auto status_code = static_cast<int>(response->status_code());
  if (!IsSuccessfulHttpStatus(status_code)) {
    throw std::runtime_error("Huddle token-backend returned HTTP " + std::to_string(status_code));
  }

  const auto json = userver::formats::json::FromString(response->body());
  HuddleResult result;
  result.meeting_ref = json["meetingRef"].As<std::string>("");
  result.invitation_url = json["invitationUrl"].As<std::string>("");
  result.scheduled_start = json["scheduledStart"].As<std::string>("");
  result.scheduled_end = json["scheduledEnd"].As<std::string>("");
  if (result.meeting_ref.empty() || result.invitation_url.empty()) {
    throw std::runtime_error("Huddle token-backend returned an incomplete meeting response");
  }
  return result;
}

}  // namespace cppwiki::server::service
