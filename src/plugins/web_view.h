#ifndef CPPWIKI_SRC_PLUGINS_WEB_VIEW_H_
#define CPPWIKI_SRC_PLUGINS_WEB_VIEW_H_

#include <QString>
#include <QWebEngineView>

class QObject;

namespace cppwiki::plugins {

// Hosts a plugin's web UI page in the same QWebEngine runtime as the document editor. The
// page talks to `bridge` through QWebChannel under `bridge_object_name`; it is resolved relative
// to `asset_directory` (the host's Vite dist directory). A missing page renders a readable
// fallback instead of a blank pane.
class PluginWebView final : public QWebEngineView {
  Q_OBJECT

 public:
  PluginWebView(const QString& asset_directory, const QString& page_file, QObject* bridge,
                const QString& bridge_object_name, QWidget* parent = nullptr);
  PluginWebView(const PluginWebView&) = delete;
  auto operator=(const PluginWebView&) -> PluginWebView& = delete;
  ~PluginWebView() override;

 private:
  void InstallWebChannelScript();
};

}  // namespace cppwiki::plugins

#endif  // CPPWIKI_SRC_PLUGINS_WEB_VIEW_H_
