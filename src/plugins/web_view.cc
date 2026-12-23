#include "plugins/web_view.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUrl>
#include <QWebChannel>
#include <QWebEnginePage>
#include <QWebEngineScript>
#include <QWebEngineScriptCollection>
#include <QWebEngineSettings>
#include <QWidget>
#include <string>

namespace cppwiki::plugins {
namespace {

auto EscapeHtml(const QString& value) -> QString {
  return value.toHtmlEscaped();
}

}  // namespace

PluginWebView::PluginWebView(const QString& asset_directory, const QString& page_file,
                             QObject* bridge, const QString& bridge_object_name, QWidget* parent)
    : QWebEngineView(parent) {
  setObjectName(QStringLiteral("pluginWebView"));
  page()->setBackgroundColor(QColor(QStringLiteral("#282b33")));
  if (bridge != nullptr) {
    bridge->setParent(this);
  }
  auto* channel = new QWebChannel(this);
  if (bridge != nullptr) {
    channel->registerObject(bridge_object_name, bridge);
  }
  page()->setWebChannel(channel);
  InstallWebChannelScript();

  if (auto* settings = page()->settings(); settings != nullptr) {
    settings->setAttribute(QWebEngineSettings::LocalContentCanAccessFileUrls, true);
    settings->setAttribute(QWebEngineSettings::JavascriptEnabled, true);
  }

  const auto page_path = QDir(asset_directory).filePath(page_file);
  if (!asset_directory.isEmpty() && QFileInfo::exists(page_path)) {
    load(QUrl::fromLocalFile(QFileInfo(page_path).absoluteFilePath()));
    return;
  }
  setHtml(QStringLiteral(
              "<!doctype html><html><body style=\"margin:0;padding:32px;background:#282b33;"
              "color:#fff;font-family:Inter,system-ui,sans-serif\"><h2>%1</h2>"
              "<p style=\"color:#9aa3b8\">The web UI bundle is missing. Build "
              "<code>frontend/editor</code> (npm ci &amp;&amp; npm run build).</p></body></html>")
              .arg(EscapeHtml(page_file)));
}

PluginWebView::~PluginWebView() = default;

void PluginWebView::InstallWebChannelScript() {
  QFile script_file(QStringLiteral(":/qtwebchannel/qwebchannel.js"));
  if (!script_file.open(QIODevice::ReadOnly)) {
    return;
  }
  QWebEngineScript script;
  script.setName(QStringLiteral("qwebchannel"));
  script.setSourceCode(QString::fromUtf8(script_file.readAll()));
  script.setInjectionPoint(QWebEngineScript::DocumentCreation);
  script.setWorldId(QWebEngineScript::MainWorld);
  script.setRunsOnSubFrames(false);
  page()->scripts().insert(script);
}

}  // namespace cppwiki::plugins
