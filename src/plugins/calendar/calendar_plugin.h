#ifndef CPPWIKI_SRC_PLUGINS_CALENDAR_CALENDAR_PLUGIN_H_
#define CPPWIKI_SRC_PLUGINS_CALENDAR_CALENDAR_PLUGIN_H_

#include <memory>
#include <string_view>

#include "plugins/api/plugin.h"
#include "plugins/api/ui.h"

namespace cppwiki::plugins {

class PluginHost;

inline constexpr std::string_view kCalendarPluginId = "cppwiki.calendar";
inline constexpr std::string_view kCalendarRailContributionId = "calendar";
inline constexpr std::string_view kCalendarWorkspaceDefault = "default";
inline constexpr std::string_view kCalendarWorkspaceSettingsKey =
    "plugin.cppwiki.calendar.workspace_id";

inline constexpr std::string_view kCalendarPluginManifest = R"json({
  "id": "cppwiki.calendar",
  "name": "Calendar",
  "version": "0.1.0",
  "api_version": 1,
  "min_platform_version": "0.4.0",
  "kind": "view",
  "contributes": [
    { "slot": "rail.mode", "id": "calendar", "title": "Calendar", "surface": "native" }
  ],
  "permissions": {
    "documents": {
      "read": ["calendarEvent", "clientProfile", "colleagueProfile", "colleagueGroup"],
      "write": ["calendarEvent", "clientProfile", "colleagueProfile", "colleagueGroup"]
    }
  }
})json";

// Tier A calendar view plugin. The native calendar view reads/writes calendar domain documents
// through the scoped DocumentAccess facade; the plugin itself has no network, credential or
// filesystem permission.
class CalendarPlugin final : public IViewPlugin {
 public:
  CalendarPlugin() = default;
  CalendarPlugin(const CalendarPlugin&) = delete;
  auto operator=(const CalendarPlugin&) -> CalendarPlugin& = delete;
  ~CalendarPlugin() override = default;

  auto Start(IPluginContext& context) -> bool override;
  void Stop() override;
  auto CreateView(IViewContext& context) -> QWidget* override;

 private:
  IPluginContext* context_ = nullptr;
};

// Registers the production calendar manifest and factory. Returns an empty string on success.
[[nodiscard]] auto RegisterCalendarPlugin(PluginHost& host) -> std::string;

}  // namespace cppwiki::plugins

#endif  // CPPWIKI_SRC_PLUGINS_CALENDAR_CALENDAR_PLUGIN_H_
