#ifndef CPPWIKI_SRC_SERVER_SERVICE_HUDDLE_SERVICE_H_
#define CPPWIKI_SRC_SERVER_SERVICE_HUDDLE_SERVICE_H_

#include <cstdint>
#include <string>
#include <userver/clients/http/client.hpp>

namespace cppwiki::server::service {

struct HuddleConfig final {
  bool enabled = false;
  std::string token_backend_url;
  std::string account_bearer;
  std::uint32_t duration_minutes = 60;
};

struct HuddleResult final {
  std::string meeting_ref;
  std::string invitation_url;
  std::string scheduled_start;
  std::string scheduled_end;
};

// Creates a Huddle meeting in the dedicated CppWiki token-backend. The token-backend account
// bearer and the LiveKit issuer stay server-side; desktop clients only receive the invitation URL.
// The token-backend creates a new meeting and invitation; the caller posts the URL into the Matrix
// room. The invitation is valid for the scheduled window (default one hour).
class HuddleService final {
 public:
  HuddleService(userver::clients::http::Client& http_client, HuddleConfig config);

  [[nodiscard]] auto IsConfigured() const -> bool;

  [[nodiscard]] auto CreateHuddle() const -> HuddleResult;

 private:
  userver::clients::http::Client& http_client_;
  HuddleConfig config_;
};

}  // namespace cppwiki::server::service

#endif  // CPPWIKI_SRC_SERVER_SERVICE_HUDDLE_SERVICE_H_
