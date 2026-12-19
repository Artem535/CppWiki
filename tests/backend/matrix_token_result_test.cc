#include "backend/matrix_token_result.h"

#include <QJsonObject>
#include <cstdlib>
#include <string_view>

namespace {

auto Require(bool condition, std::string_view message) -> void {
  if (!condition) {
    std::exit(EXIT_FAILURE);
  }
}

auto TestParsesSessionId() -> void {
  const QJsonObject result{
      {QStringLiteral("homeserverUrl"), QStringLiteral("https://matrix.example.test")},
      {QStringLiteral("userId"), QStringLiteral("@alice:example.test")},
      {QStringLiteral("deviceId"), QStringLiteral("cppwiki-device-1")},
      {QStringLiteral("accessToken"), QStringLiteral("dummy")},
      {QStringLiteral("expiresAt"), QStringLiteral("2026-12-19T20:00:00Z")},
      {QStringLiteral("sessionId"), QStringLiteral("mas-session-001")},
  };

  const auto token = cppwiki::backend::ParseMatrixTokenResult(result);
  Require(token.has_value(), "a complete Matrix token result must parse");
  Require(token->homeserver_url == QStringLiteral("https://matrix.example.test"),
          "homeserver url must be parsed");
  Require(token->user_id == QStringLiteral("@alice:example.test"), "user id must be parsed");
  Require(token->device_id == QStringLiteral("cppwiki-device-1"), "device id must be parsed");
  Require(token->access_token == QStringLiteral("dummy"), "access token must be parsed");
  Require(token->expires_at == QStringLiteral("2026-12-19T20:00:00Z"), "expiresAt must be parsed");
  Require(token->session_id == QStringLiteral("mas-session-001"),
          "sessionId must be parsed so the desktop can refresh and revoke the session");
}

auto TestRejectsIncompleteResult() -> void {
  const QJsonObject result{
      {QStringLiteral("homeserverUrl"), QStringLiteral("https://matrix.example.test")},
      {QStringLiteral("userId"), QStringLiteral("@alice:example.test")},
      {QStringLiteral("deviceId"), QStringLiteral("cppwiki-device-1")},
  };
  Require(!cppwiki::backend::ParseMatrixTokenResult(result).has_value(),
          "a result without an access token must be rejected");
}

auto TestRejectsResultWithoutSessionId() -> void {
  const QJsonObject result{
      {QStringLiteral("homeserverUrl"), QStringLiteral("https://matrix.example.test")},
      {QStringLiteral("userId"), QStringLiteral("@alice:example.test")},
      {QStringLiteral("deviceId"), QStringLiteral("cppwiki-device-1")},
      {QStringLiteral("accessToken"), QStringLiteral("dummy")},
  };
  Require(!cppwiki::backend::ParseMatrixTokenResult(result).has_value(),
          "a result without a sessionId must be rejected so the session can be revoked");
}

}  // namespace

auto main() -> int {
  TestParsesSessionId();
  TestRejectsIncompleteResult();
  TestRejectsResultWithoutSessionId();
  return EXIT_SUCCESS;
}
