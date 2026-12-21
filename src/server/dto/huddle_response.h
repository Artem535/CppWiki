#ifndef CPPWIKI_SRC_SERVER_DTO_HUDDLE_RESPONSE_H_
#define CPPWIKI_SRC_SERVER_DTO_HUDDLE_RESPONSE_H_

#include <rfl/Rename.hpp>
#include <string>

namespace cppwiki::server::dto {

struct HuddleResultDto final {
  rfl::Rename<"meetingRef", std::string> meeting_ref;
  rfl::Rename<"invitationUrl", std::string> invitation_url;
  rfl::Rename<"scheduledStart", std::string> scheduled_start;
  rfl::Rename<"scheduledEnd", std::string> scheduled_end;
};

}  // namespace cppwiki::server::dto

#endif  // CPPWIKI_SRC_SERVER_DTO_HUDDLE_RESPONSE_H_
