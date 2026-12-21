#include "plugins/mail/mail_plugin.h"

#include <QWidget>
#include <memory>
#include <string>

#include "plugins/host.h"
#include "plugins/mail/mail_view.h"

namespace cppwiki::plugins {

auto MailPlugin::Start(IPluginContext& context) -> bool {
  context_ = &context;
  return true;
}

void MailPlugin::Stop() {
  context_ = nullptr;
}

auto MailPlugin::CreateView(IViewContext& context) -> QWidget* {
  (void)context;
  if (context_ == nullptr) {
    return nullptr;
  }
  return new mail::MailView(*context_);
}

auto RegisterMailPlugin(PluginHost& host) -> std::string {
  return host.Register(kMailPluginManifest, PluginTier::kNative,
                       []() -> std::unique_ptr<IPlugin> { return std::make_unique<MailPlugin>(); });
}

}  // namespace cppwiki::plugins
