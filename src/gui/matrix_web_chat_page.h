#ifndef CPPWIKI_SRC_GUI_MATRIX_WEB_CHAT_PAGE_H_
#define CPPWIKI_SRC_GUI_MATRIX_WEB_CHAT_PAGE_H_

#include <QString>
#include <QWidget>

class QTcpServer;
class QTcpSocket;
class QWebChannel;
class QWebEngineView;

namespace cppwiki::backend {
class BackendClient;
}  // namespace cppwiki::backend

namespace cppwiki::gui {

class ChatBridge;

// Hosts the Slack-like Matrix chat frontend in a QWebEngineView. The CppWiki browser profile and
// QWebChannel transport are the same ones used by the document editor; the only C++ object exposed
// to the page is ChatBridge, which supplies the broker-issued Matrix session.
class MatrixWebChatPage final : public QWidget {
  Q_OBJECT

 public:
  explicit MatrixWebChatPage(QWidget* parent = nullptr);
  ~MatrixWebChatPage() override;

  MatrixWebChatPage(const MatrixWebChatPage&) = delete;
  auto operator=(const MatrixWebChatPage&) -> MatrixWebChatPage& = delete;

  void SetChatDistDirectory(const QString& directory);
  void SetBackendClient(backend::BackendClient* backend);
  void RequestBrokerToken(bool force = false);
  void HandleAuthTokenChanged(const QString& access_token);

 private:
  void LoadChat();
  void InstallWebChannelScript();
  void StartAssetServer();
  void HandleAssetConnections();

  QWebEngineView* view_ = nullptr;
  QWebChannel* channel_ = nullptr;
  ChatBridge* bridge_ = nullptr;
  QTcpServer* asset_server_ = nullptr;
  QString chat_dist_directory_;
  bool loaded_ = false;
};

}  // namespace cppwiki::gui

#endif  // CPPWIKI_SRC_GUI_MATRIX_WEB_CHAT_PAGE_H_
