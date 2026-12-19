#ifndef CPPWIKI_SRC_BACKEND_MATRIX_TOKEN_RESULT_H_
#define CPPWIKI_SRC_BACKEND_MATRIX_TOKEN_RESULT_H_

#include <QJsonObject>
#include <QString>
#include <optional>

namespace cppwiki::backend {

struct MatrixTokenResult final {
  QString homeserver_url;
  QString user_id;
  QString device_id;
  QString access_token;
  QString expires_at;
  QString session_id;
};

// Parses the `result` object of /api/v1/chat/matrix-token. Kept outside
// BackendClient so the wire contract can be tested without a network stack.
inline auto ParseMatrixTokenResult(const QJsonObject& result) -> std::optional<MatrixTokenResult> {
  MatrixTokenResult token;
  token.homeserver_url = result.value(QStringLiteral("homeserverUrl")).toString();
  token.user_id = result.value(QStringLiteral("userId")).toString();
  token.device_id = result.value(QStringLiteral("deviceId")).toString();
  token.access_token = result.value(QStringLiteral("accessToken")).toString();
  token.expires_at = result.value(QStringLiteral("expiresAt")).toString();
  token.session_id = result.value(QStringLiteral("sessionId")).toString();
  if (token.homeserver_url.isEmpty() || token.user_id.isEmpty() || token.device_id.isEmpty() ||
      token.access_token.isEmpty() || token.session_id.isEmpty()) {
    return std::nullopt;
  }
  return token;
}

}  // namespace cppwiki::backend

#endif  // CPPWIKI_SRC_BACKEND_MATRIX_TOKEN_RESULT_H_
