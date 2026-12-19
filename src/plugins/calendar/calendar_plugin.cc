#include "plugins/calendar/calendar_plugin.h"

#include <QWidget>
#include <memory>
#include <string>

#include "plugins/calendar/calendar_view.h"
#include "plugins/host.h"

namespace cppwiki::plugins {

auto CalendarPlugin::Start(IPluginContext& context) -> bool {
  context_ = &context;
  return true;
}

void CalendarPlugin::Stop() {
  context_ = nullptr;
}

auto CalendarPlugin::CreateView(IViewContext& context) -> QWidget* {
  (void)context;
  if (context_ == nullptr) {
    return nullptr;
  }
  return new calendar::CalendarView(*context_);
}

auto RegisterCalendarPlugin(PluginHost& host) -> std::string {
  return host.Register(
      kCalendarPluginManifest, PluginTier::kNative,
      []() -> std::unique_ptr<IPlugin> { return std::make_unique<CalendarPlugin>(); });
}

}  // namespace cppwiki::plugins
