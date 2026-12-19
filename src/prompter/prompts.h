#ifndef CPPWIKI_SRC_PROMPTER_PROMPTS_H_
#define CPPWIKI_SRC_PROMPTER_PROMPTS_H_

#include <QString>
#include <string_view>

namespace cppwiki::prompter {

// Returns the prompt text for a Sessio call-prompter prompt resource name (for example
// "summary_leaf.txt"), or an empty string for an unknown name.
[[nodiscard]] auto PromptByName(std::string_view name) -> QString;

}  // namespace cppwiki::prompter

#endif  // CPPWIKI_SRC_PROMPTER_PROMPTS_H_
