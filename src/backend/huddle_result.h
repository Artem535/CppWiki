#ifndef CPPWIKI_SRC_BACKEND_HUDDLE_RESULT_H_
#define CPPWIKI_SRC_BACKEND_HUDDLE_RESULT_H_

#include <QJsonObject>
#include <QString>
#include <optional>

namespace cppwiki::backend {

struct HuddleResult final {
  QString invitation_url;
  QString meeting_ref;
  QString scheduled_start;
  QString scheduled_end;
};

// Parses the `result` object of /api/v1/chat/huddle. The invitation URL is the only credential
// needed to join the Huddle; the call-service account bearer never leaves the server.
inline auto ParseHuddleResult(const QJsonObject& result) -> std::optional<HuddleResult> {
  HuddleResult huddle;
  huddle.invitation_url = result.value(QStringLiteral("invitationUrl")).toString();
  huddle.meeting_ref = result.value(QStringLiteral("meetingRef")).toString();
  huddle.scheduled_start = result.value(QStringLiteral("scheduledStart")).toString();
  huddle.scheduled_end = result.value(QStringLiteral("scheduledEnd")).toString();
  if (huddle.invitation_url.isEmpty() || huddle.meeting_ref.isEmpty()) {
    return std::nullopt;
  }
  return huddle;
}

}  // namespace cppwiki::backend

#endif  // CPPWIKI_SRC_BACKEND_HUDDLE_RESULT_H_
