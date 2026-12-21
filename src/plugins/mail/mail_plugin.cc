#include "plugins/mail/mail_plugin.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QWidget>
#include <memory>
#include <string>

#include "plugins/host.h"
#include "plugins/mail/mail_web_bridge.h"
#include "plugins/web_view.h"

namespace cppwiki::plugins {

auto MakeMailPluginManifest(const std::vector<std::string>& ews_hosts) -> std::string {
  auto manifest =
      QJsonDocument::fromJson(QByteArray(kMailPluginManifest.data(),
                                         static_cast<qsizetype>(kMailPluginManifest.size())))
          .object();
  if (!ews_hosts.empty()) {
    auto permissions = manifest.value(QStringLiteral("permissions")).toObject();
    QJsonArray network;
    for (const auto& host : ews_hosts) {
      network.append(QString::fromStdString(host));
    }
    permissions.insert(QStringLiteral("network"), network);
    permissions.insert(
        QStringLiteral("credentials"),
        QJsonArray{QString::fromUtf8(kMailEwsPasswordCredentialId.data(),
                                     static_cast<qsizetype>(kMailEwsPasswordCredentialId.size()))});
    manifest.insert(QStringLiteral("permissions"), permissions);
  }
  return QJsonDocument(manifest).toJson(QJsonDocument::Compact).toStdString();
}

MailPlugin::MailPlugin(std::vector<std::string> ews_allowed_hosts)
    : ews_allowed_hosts_(std::move(ews_allowed_hosts)) {}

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
  auto* bridge =
      new mail::MailWebBridge(context_->Documents(), context_->Settings(), context_->Storage(),
                              context_->Credentials(), ews_allowed_hosts_);
  return new PluginWebView(QString::fromStdString(context.WebAssetDirectory()),
                           QStringLiteral("mail.html"), bridge, QStringLiteral("cppwikiMail"));
}

auto RegisterMailPlugin(PluginHost& host, std::vector<std::string> ews_allowed_hosts)
    -> std::string {
  const auto manifest = MakeMailPluginManifest(ews_allowed_hosts);
  return host.Register(manifest, PluginTier::kNative,
                       [hosts = std::move(ews_allowed_hosts)]() -> std::unique_ptr<IPlugin> {
                         return std::make_unique<MailPlugin>(hosts);
                       });
}

}  // namespace cppwiki::plugins
