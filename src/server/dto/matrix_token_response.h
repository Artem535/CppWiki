#ifndef CPPWIKI_SRC_SERVER_DTO_MATRIX_TOKEN_RESPONSE_H_
#define CPPWIKI_SRC_SERVER_DTO_MATRIX_TOKEN_RESPONSE_H_

#include <optional>
#include <rfl/Rename.hpp>
#include <string>

namespace cppwiki::server::dto {

struct MatrixTokenRequestDto final {
  rfl::Rename<"deviceId", std::string> device_id;
};

struct MatrixTokenResultDto final {
  rfl::Rename<"homeserverUrl", std::string> homeserver_url;
  rfl::Rename<"userId", std::string> user_id;
  rfl::Rename<"deviceId", std::string> device_id;
  rfl::Rename<"accessToken", std::string> access_token;
  rfl::Rename<"expiresAt", std::optional<std::string>> expires_at;
  rfl::Rename<"sessionId", std::string> session_id;
};

struct MatrixTokenRevokeRequestDto final {
  rfl::Rename<"sessionId", std::string> session_id;
};

struct MatrixTokenRevokeResultDto final {
  rfl::Rename<"revoked", bool> revoked{true};
};

}  // namespace cppwiki::server::dto

#endif  // CPPWIKI_SRC_SERVER_DTO_MATRIX_TOKEN_RESPONSE_H_
