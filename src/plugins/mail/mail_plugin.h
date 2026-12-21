#ifndef CPPWIKI_SRC_PLUGINS_MAIL_MAIL_PLUGIN_H_
#define CPPWIKI_SRC_PLUGINS_MAIL_MAIL_PLUGIN_H_

#include <memory>
#include <string_view>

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
      "read": ["calendarEvent", "clientProfile", "colleagueProfile", "colleagueGroup"]
    },
    "filesystem": ["plugin-data"]
  }
})json";

// Tier A mail plugin core. It consumes calendar documents and plugin-data storage only; the
// EWS transport adapter is a later slice that will add network/credential permissions.
class MailPlugin final : public IViewPlugin {
 public:
  MailPlugin() = default;
  MailPlugin(const MailPlugin&) = delete;
  auto operator=(const MailPlugin&) -> MailPlugin& = delete;
  ~MailPlugin() override = default;

  auto Start(IPluginContext& context) -> bool override;
  void Stop() override;
  auto CreateView(IViewContext& context) -> QWidget* override;

 private:
  IPluginContext* context_ = nullptr;
};

[[nodiscard]] auto RegisterMailPlugin(PluginHost& host) -> std::string;

}  // namespace cppwiki::plugins

#endif  // CPPWIKI_SRC_PLUGINS_MAIL_MAIL_PLUGIN_H_
