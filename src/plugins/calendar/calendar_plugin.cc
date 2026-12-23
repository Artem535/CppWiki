#include "plugins/calendar/calendar_plugin.h"

#include <QWidget>
#include <memory>
#include <string>

#include "plugins/calendar/calendar_web_bridge.h"
#include "plugins/host.h"
#include "plugins/web_view.h"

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
  auto* bridge = new calendar::CalendarWebBridge(context_->Documents(), context_->Settings());
  return new PluginWebView(QString::fromStdString(context.WebAssetDirectory()),
                           QStringLiteral("calendar.html"), bridge,
                           QStringLiteral("cppwikiCalendar"));
}

auto RegisterCalendarPlugin(PluginHost& host) -> std::string {
  return host.Register(
      kCalendarPluginManifest, PluginTier::kNative,
      []() -> std::unique_ptr<IPlugin> { return std::make_unique<CalendarPlugin>(); });
}

}  // namespace cppwiki::plugins
