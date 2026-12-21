#include "backend/huddle_result.h"

#include <QJsonObject>
#include <cstdlib>
#include <string_view>

namespace {

auto Require(bool condition, std::string_view message) -> void {
  if (!condition) {
    std::exit(EXIT_FAILURE);
  }
}

auto TestParsesInvitation() -> void {
  const QJsonObject result{
      {QStringLiteral("meetingRef"), QStringLiteral("mtg_123")},
      {QStringLiteral("invitationUrl"),
       QStringLiteral("https://api.cppwiki.ru/join#code=test&passcode=000000")},
      {QStringLiteral("scheduledStart"), QStringLiteral("2026-12-21T14:00:00Z")},
      {QStringLiteral("scheduledEnd"), QStringLiteral("2026-12-21T15:00:00Z")},
  };
  const auto huddle = cppwiki::backend::ParseHuddleResult(result);
  Require(huddle.has_value(), "a complete Huddle result must parse");
  Require(huddle->invitation_url ==
              QStringLiteral("https://api.cppwiki.ru/join#code=test&passcode=000000"),
          "the invitation URL must be parsed");
  Require(huddle->meeting_ref == QStringLiteral("mtg_123"), "the meeting reference must be parsed");
  Require(huddle->scheduled_start == QStringLiteral("2026-12-21T14:00:00Z"),
          "the scheduled start must be parsed");
  Require(huddle->scheduled_end == QStringLiteral("2026-12-21T15:00:00Z"),
          "the scheduled end must be parsed");
}

auto TestRejectsIncompleteResult() -> void {
  const QJsonObject result{
      {QStringLiteral("meetingRef"), QStringLiteral("mtg_123")},
  };
  Require(!cppwiki::backend::ParseHuddleResult(result).has_value(),
          "a Huddle result without an invitation URL must be rejected");
}

}  // namespace

auto main() -> int {
  TestParsesInvitation();
  TestRejectsIncompleteResult();
  return EXIT_SUCCESS;
}
