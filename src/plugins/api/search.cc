#include "plugins/api/search.h"

namespace cppwiki::plugins {

auto ToString(SearchStatus status) -> std::string_view {
  switch (status) {
    case SearchStatus::kOk:
      return "ok";
    case SearchStatus::kNoData:
      return "no_data";
    case SearchStatus::kError:
      return "error";
  }
  return "error";
}

}  // namespace cppwiki::plugins
