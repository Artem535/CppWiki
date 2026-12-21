#include "gui/matrix_web_chat_page.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUrl>
#include <QVBoxLayout>
#include <QWebChannel>
#include <QWebEnginePage>
#include <QWebEnginePermission>
#include <QWebEngineScript>
#include <QWebEngineScriptCollection>
#include <QWebEngineView>

#include "backend/backend_client.h"
#include "core/constants.h"
#include "core/qt_string.h"
#include "gui/chat_bridge.h"

namespace cppwiki::gui {

MatrixWebChatPage::MatrixWebChatPage(QWidget* parent) : QWidget(parent) {
  setObjectName(QStringLiteral("matrixWebChatPage"));

  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  view_ = new QWebEngineView(this);
  view_->setObjectName(QStringLiteral("matrixWebChatView"));
  layout->addWidget(view_);

  channel_ = new QWebChannel(this);
  bridge_ = new ChatBridge(this);
  channel_->registerObject(ToQString(constants::kMatrixChatBridgeObjectName), bridge_);
  view_->page()->setWebChannel(channel_);
  InstallWebChannelScript();

  // The chat's voice-clip recorder needs microphone capture. Only audio capture is granted;
  // every other permission request (video, geolocation, notifications, clipboard, ...) is denied.
  connect(view_->page(), &QWebEnginePage::permissionRequested, this,
          [](QWebEnginePermission permission) {
            if (permission.permissionType() ==
                QWebEnginePermission::PermissionType::MediaAudioCapture) {
              permission.grant();
            } else {
              permission.deny();
            }
          });
}

MatrixWebChatPage::~MatrixWebChatPage() = default;

void MatrixWebChatPage::InstallWebChannelScript() {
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
  view_->page()->scripts().insert(script);
}

void MatrixWebChatPage::SetChatDistDirectory(const QString& directory) {
  if (loaded_ && chat_dist_directory_ == directory) {
    return;
  }
  chat_dist_directory_ = directory;
  LoadChat();
}

void MatrixWebChatPage::SetBackendClient(backend::BackendClient* backend) {
  bridge_->SetBackendClient(backend);
}

void MatrixWebChatPage::RequestBrokerToken(bool force) {
  bridge_->RequestSession(force);
}

void MatrixWebChatPage::HandleAuthTokenChanged(const QString& access_token) {
  bridge_->HandleAuthTokenChanged(access_token);
}

void MatrixWebChatPage::LoadChat() {
  if (view_ == nullptr || chat_dist_directory_.isEmpty()) {
    return;
  }

  const QFileInfo chat_index(QDir(chat_dist_directory_).filePath(QStringLiteral("chat.html")));
  if (chat_index.exists() && chat_index.isFile()) {
    loaded_ = true;
    view_->load(QUrl::fromLocalFile(chat_index.absoluteFilePath()));
    return;
  }

  loaded_ = false;
  view_->setHtml(QStringLiteral(R"(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>CppWiki Chat</title>
<style>
  html, body { height: 100%; margin: 0; }
  body { display: grid; place-items: center; background: #22252c; color: #d9dde3;
         font: 14px/1.5 system-ui, sans-serif; }
  .card { max-width: 520px; padding: 28px; border: 1px solid #3d4552; border-radius: 14px;
          background: #2b3039; }
  h1 { margin: 0 0 10px; font-size: 22px; color: #eef1f5; }
  code { padding: 2px 6px; border-radius: 4px; background: #1f232a; }
</style>
</head>
<body>
  <div class="card">
    <h1>Chat bundle is not built</h1>
    <p>The web chat page is hosted by QWebEngine, but its Vite bundle is missing from the editor
       distribution.</p>
    <p>Build the frontend with <code>npm run build</code> in <code>frontend/editor</code> (or enable
       <code>CPPWIKI_BUILD_EDITOR_BUNDLE_WITH_APP</code>) and reopen Chat.</p>
  </div>
</body>
</html>
)"));
}

}  // namespace cppwiki::gui
