#ifndef CPPWIKI_SRC_PLUGINS_API_SEARCH_H_
#define CPPWIKI_SRC_PLUGINS_API_SEARCH_H_

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace cppwiki::plugins {

// A search provider returns either ranked hits ("ok"), an explicit "no data" result (nothing
// searchable is available yet), or a provider error. An empty successful result is reserved for
// "the workspace was searched and matched nothing"; it must not be used to hide an empty index.
enum class SearchStatus { kOk, kNoData, kError };

[[nodiscard]] auto ToString(SearchStatus status) -> std::string_view;

// Provenance for one hit. `span_start`/`span_end` are UTF-8 byte offsets into the
// DocumentAccessEntry::text that was indexed: the title, a newline, then the kind's plain-text
// body. The snippet is a short human-readable excerpt around the match.
struct SearchHit {
  std::string document_id;
  std::string kind;
  std::string title;
  std::string workspace_id;
  std::string snippet;
  std::size_t span_start = 0;
  std::size_t span_end = 0;
  double score = 0.0;
};

struct SearchResponse {
  SearchStatus status = SearchStatus::kOk;
  std::vector<SearchHit> hits;
  std::string message;
};

// One provider's result block in unified search. The shell treats every block generically; it
// never branches on the provider id.
struct SearchProviderResult {
  std::string provider_id;
  std::string provider_name;
  SearchResponse response;
};

class ISearchProvider {
 public:
  virtual ~ISearchProvider() = default;

  // Called synchronously by the host on its executor. Must not access the repository, network or
  // filesystem directly; all document access goes through IDocumentAccess.
  virtual auto Search(std::string_view query) -> SearchResponse = 0;
};

}  // namespace cppwiki::plugins

#endif  // CPPWIKI_SRC_PLUGINS_API_SEARCH_H_
