#ifndef CPPWIKI_SRC_CALL_CALL_EVENTS_H_
#define CPPWIKI_SRC_CALL_CALL_EVENTS_H_

#include <string_view>

namespace cppwiki::call {

// Versioned event topics defined with the meeting call service.
inline constexpr std::string_view kCallCommandTopic = "meeting.call.command.v1";
inline constexpr std::string_view kCallStateTopic = "meeting.call.state.v1";
inline constexpr std::string_view kTranscriptPhraseTopic = "meeting.transcript.phrase.v1";

}  // namespace cppwiki::call

#endif  // CPPWIKI_SRC_CALL_CALL_EVENTS_H_
