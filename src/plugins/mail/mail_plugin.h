#ifndef CPPWIKI_SRC_PLUGINS_MAIL_MAIL_PLUGIN_H_
#define CPPWIKI_SRC_PLUGINS_MAIL_MAIL_PLUGIN_H_

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "plugins/api/plugin.h"
#include "plugins/api/ui.h"

namespace cppwiki::plugins {

class PluginHost;

inline constexpr std::string_view kMailPluginId = "cppwiki.mail";
inline constexpr std::string_view kMailRailContributionId = "mail";
inline constexpr std::string_view kMailOrganizerNameSettingsKey =
    "plugin.cppwiki.mail.organizer_name";
inline constexpr std::string_view kMailOrganizerEmailSettingsKey =
    "plugin.cppwiki.mail.organizer_email";
inline constexpr std::string_view kMailEwsUrlSettingsKey = "plugin.cppwiki.mail.ews_url";
inline constexpr std::string_view kMailEwsDomainSettingsKey = "plugin.cppwiki.mail.ews_domain";
inline constexpr std::string_view kMailEwsUsernameSettingsKey = "plugin.cppwiki.mail.ews_username";
inline constexpr std::string_view kMailEwsAuthSettingsKey = "plugin.cppwiki.mail.ews_auth";
inline constexpr std::string_view kMailEwsPasswordCredentialId = "ews-password";
inline constexpr std::string_view kMailCalendarWorkspaceSettingsKey =
    "plugin.cppwiki.mail.calendar_workspace_id";
inline constexpr std::string_view kMailCalendarWorkspaceDefault = "default";

inline constexpr std::string_view kMailPluginManifest = R"json({
  "id": "cppwiki.mail",
  "name": "Mail",
  "version": "0.1.0",
  "api_version": 1,
  "min_platform_version": "0.4.0",
  "kind": "view",
  "contributes": [
    { "slot": "rail.mode", "id": "mail", "title": "Mail", "surface": "native" }
  ],
  "permissions": {
    "documents": {
      "read": ["calendarEvent", "clientProfile", "colleagueProfile", "colleagueGroup"],
      "write": ["calendarEvent"]
    },
    "filesystem": ["plugin-data"]
  }
})json";

// The EWS URL host is read from settings at application startup and added to the manifest's
// network allowlist. ews-cpp uses libcurl, so the adapter also rechecks the current URL host
// against this runtime list before each send. An EWS host change needs an application restart.
[[nodiscard]] auto MakeMailPluginManifest(const std::vector<std::string>& ews_hosts) -> std::string;

// Tier A mail plugin. It consumes calendar documents, plugin-data storage and, when configured,
// the EWS endpoint/password through the manifest's dynamic network/credential permissions.
class MailPlugin final : public IViewPlugin {
 public:
  explicit MailPlugin(std::vector<std::string> ews_allowed_hosts);
  MailPlugin(const MailPlugin&) = delete;
  auto operator=(const MailPlugin&) -> MailPlugin& = delete;
  ~MailPlugin() override = default;

  auto Start(IPluginContext& context) -> bool override;
  void Stop() override;
  auto CreateView(IViewContext& context) -> QWidget* override;

 private:
  IPluginContext* context_ = nullptr;
  std::vector<std::string> ews_allowed_hosts_;
};

[[nodiscard]] auto RegisterMailPlugin(PluginHost& host,
                                      std::vector<std::string> ews_allowed_hosts = {})
    -> std::string;

}  // namespace cppwiki::plugins

#endif  // CPPWIKI_SRC_PLUGINS_MAIL_MAIL_PLUGIN_H_
