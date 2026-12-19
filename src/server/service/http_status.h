#ifndef CPPWIKI_SRC_SERVER_SERVICE_HTTP_STATUS_H_
#define CPPWIKI_SRC_SERVER_SERVICE_HTTP_STATUS_H_

namespace cppwiki::server::service {

// userver's HttpResponse::IsOk() only accepts 200. MAS creates personal sessions with
// 201 Created and may revoke them with 204 No Content, so external calls need the full
// 2xx range.
inline auto IsSuccessfulHttpStatus(int status_code) -> bool {
  return status_code >= 200 && status_code < 300;
}

}  // namespace cppwiki::server::service

#endif  // CPPWIKI_SRC_SERVER_SERVICE_HTTP_STATUS_H_
