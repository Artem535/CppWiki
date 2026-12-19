#ifndef CPPWIKI_SRC_PLUGINS_OUTLINE_CONNECTOR_OUTLINE_CONNECTOR_PLUGIN_H_
#define CPPWIKI_SRC_PLUGINS_OUTLINE_CONNECTOR_OUTLINE_CONNECTOR_PLUGIN_H_

#include <memory>
#include <string_view>

#include "plugins/api/connector.h"
#include "plugins/api/plugin.h"

namespace cppwiki::plugins {

class PluginHost;

inline constexpr std::string_view kOutlineConnectorPluginId = "cppwiki.connector.outline";
inline constexpr std::string_view kOutlineBaseUrlDefault = "https://saleswiki.raftds.com";
inline constexpr std::string_view kOutlineWorkspaceDefault = "sales-wiki";
inline constexpr std::string_view kOutlineCredentialId = "outline-token";

// Full QSettings keys (the host prefixes plugin.<id>. before passing them to ScopedSettings).
// The settings dialog writes these keys; the connector reads the short names through the facade.
inline constexpr std::string_view kOutlineBaseUrlSettingsKey =
    "plugin.cppwiki.connector.outline.base_url";
inline constexpr std::string_view kOutlineWorkspaceSettingsKey =
    "plugin.cppwiki.connector.outline.workspace_id";
inline constexpr std::string_view kOutlineCollectionsSettingsKey =
    "plugin.cppwiki.connector.outline.collections";
inline constexpr std::string_view kOutlineSyncIntervalSettingsKey =
    "plugin.cppwiki.connector.outline.sync_interval_seconds";

inline constexpr std::string_view kOutlineConnectorManifest = R"json({
  "id": "cppwiki.connector.outline",
  "name": "Outline connector",
  "version": "0.1.0",
  "api_version": 1,
  "min_platform_version": "0.4.0",
  "kind": "connector",
  "contributes": [
    { "slot": "settings.section", "id": "status", "title": "Outline", "surface": "declarative" }
  ],
  "permissions": {
    "documents": { "read": ["markdownPage"], "write": ["markdownPage"] },
    "filesystem": ["plugin-data"],
    "network": ["saleswiki.raftds.com"],
    "credentials": ["outline-token"],
    "events": {
      "publish": ["connector.outline.status.v1"],
      "subscribe": ["connector.outline.command.v1"]
    }
  }
})json";

// Tier A connector syncing the saleswiki Outline instance into read-only markdownPage documents
// in one local workspace. It owns a worker thread, persists its sync state in its plugin-data
// directory, and never accesses the repository, network or keychain directly.
class OutlineConnectorPlugin final : public IPlugin, public IConnector {
 public:
  OutlineConnectorPlugin();
  OutlineConnectorPlugin(const OutlineConnectorPlugin&) = delete;
  auto operator=(const OutlineConnectorPlugin&) -> OutlineConnectorPlugin& = delete;
  ~OutlineConnectorPlugin() override;

  auto Start(IPluginContext& context) -> bool override;
  void Stop() override;

  auto SyncNow(bool full_reconcile = false) -> bool override;
  [[nodiscard]] auto Status() const -> ConnectorStatus override;

 private:
  struct State;
  std::shared_ptr<State> state_;
};

// Registers the production Outline connector manifest and factory. Returns an empty string on
// success.
[[nodiscard]] auto RegisterOutlineConnectorPlugin(PluginHost& host) -> std::string;

}  // namespace cppwiki::plugins

#endif  // CPPWIKI_SRC_PLUGINS_OUTLINE_CONNECTOR_OUTLINE_CONNECTOR_PLUGIN_H_
