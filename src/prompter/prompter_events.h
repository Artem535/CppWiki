#ifndef CPPWIKI_SRC_PROMPTER_PROMPTER_EVENTS_H_
#define CPPWIKI_SRC_PROMPTER_PROMPTER_EVENTS_H_

#include <string_view>

namespace cppwiki::prompter {

// Versioned event topics for the summary and live-prompter plugins (issue #250).
// Command: {"action":"summarize|cancel","call_id":"..."}
inline constexpr std::string_view kSummaryCommandTopic = "meeting.summary.command.v1";
// State: {"call_id":"...","generation":N,"state":"running|completed|insufficient_data|
// failed|cancelled","error":""}
inline constexpr std::string_view kSummaryStateTopic = "meeting.summary.state.v1";
// Command: {"action":"cancel|reset","call_id":"..."}
inline constexpr std::string_view kPrompterCommandTopic = "meeting.prompter.command.v1";
// Hints: {"call_id":"...","generation":N,"hints":[{"text":"...","evidence_ids":["..."]}]}
inline constexpr std::string_view kPrompterHintTopic = "meeting.prompter.hint.v1";

}  // namespace cppwiki::prompter

#endif  // CPPWIKI_SRC_PROMPTER_PROMPTER_EVENTS_H_
