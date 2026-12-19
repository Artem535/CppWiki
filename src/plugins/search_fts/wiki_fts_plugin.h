#ifndef CPPWIKI_SRC_PLUGINS_SEARCH_FTS_WIKI_FTS_PLUGIN_H_
#define CPPWIKI_SRC_PLUGINS_SEARCH_FTS_WIKI_FTS_PLUGIN_H_

#include <memory>
#include <string>
#include <string_view>

#include "plugins/api/plugin.h"
#include "plugins/api/search.h"

namespace cppwiki::plugins {

class PluginHost;
class IPluginContext;

// The production manifest declares only documents.read (all kinds) and the search.hits.v1
// publish topic: no network, credentials or filesystem access. Its search.results contribution is
// a declarative surface, so the same results can be rendered by the host without provider code.
inline constexpr std::string_view kWikiFtsManifest = R"json({
  "id": "cppwiki.search.fts",
  "name": "Wiki full-text search",
  "version": "0.1.0",
  "api_version": 1,
  "min_platform_version": "0.4.0",
  "kind": "search-provider",
  "contributes": [
    { "slot": "search.results", "id": "results", "title": "Wiki", "surface": "declarative" }
  ],
  "permissions": {
    "documents": { "read": ["*"] },
    "events": { "publish": ["search.hits.v1"], "subscribe": [] }
  }
})json";

// Tier A search-provider plugin. It builds an in-memory token index of the documents exposed by
// DocumentAccess (all access is through the scoped facade; no repository/network/filesystem), and
// reconciles that index against the catalogue on every query so creates, renames and deletes are
// reflected without a restart. It returns ranked hits with title/kind/workspace plus byte spans
// into the host-extracted search text, and an explicit no_data status when nothing is searchable.
class WikiFtsPlugin final : public IPlugin, public ISearchProvider {
 public:
  WikiFtsPlugin();
  WikiFtsPlugin(const WikiFtsPlugin&) = delete;
  auto operator=(const WikiFtsPlugin&) -> WikiFtsPlugin& = delete;
  ~WikiFtsPlugin() override;

  auto Start(IPluginContext& context) -> bool override;
  void Stop() override;

  auto Search(std::string_view query) -> SearchResponse override;

 private:
  struct State;

  void Publish(IPluginContext* context, std::string_view query, const SearchResponse& response);

  std::shared_ptr<State> state_;
};

// Registers the production wiki FTS manifest and factory. Returns an empty string on success.
[[nodiscard]] auto RegisterWikiFtsPlugin(PluginHost& host) -> std::string;

}  // namespace cppwiki::plugins

#endif  // CPPWIKI_SRC_PLUGINS_SEARCH_FTS_WIKI_FTS_PLUGIN_H_
