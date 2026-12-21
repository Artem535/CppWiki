#ifndef CPPWIKI_SRC_GUI_CHAT_BRIDGE_H_
#define CPPWIKI_SRC_GUI_CHAT_BRIDGE_H_

#include <QObject>
#include <QString>

class QTimer;

namespace cppwiki::backend {
class BackendClient;
struct HuddleResult;
struct MatrixTokenResult;
}  // namespace cppwiki::backend

namespace cppwiki::gui {

// QWebChannel object for the QWebEngine-hosted Matrix chat. It turns the CppWiki Authentik
// session into a MAS access token through the existing backend broker and hands the token to
// matrix-js-sdk. No Matrix credentials or second login are involved.
class ChatBridge final : public QObject {
  Q_OBJECT

 public:
  explicit ChatBridge(QObject* parent = nullptr);
  ~ChatBridge() override;

  ChatBridge(const ChatBridge&) = delete;
  auto operator=(const ChatBridge&) -> ChatBridge& = delete;

  void SetBackendClient(backend::BackendClient* backend);
  void RequestSession(bool force = false);
  void HandleAuthTokenChanged(const QString& access_token);

  // QWebChannel surface used by frontend/editor/src/chat.
  Q_INVOKABLE void requestSession();
  Q_INVOKABLE void requestHuddle();
  Q_INVOKABLE void openHuddle(QString invitation_url);

 signals:
  void sessionReady(QString homeserver, QString user_id, QString device_id, QString access_token,
                    QString expires_at, QString session_id);
  void sessionFailed(QString message);
  void sessionCleared();
  void huddleReady(QString invitation_url, QString meeting_ref, QString scheduled_start,
                   QString scheduled_end);
  void huddleFailed(QString message);

 private:
  [[nodiscard]] auto DeviceId() const -> QString;
  void ApplySession(const backend::MatrixTokenResult& result);
  void ClearSession();
  void RevokeSession(const QString& session_id);
  void ScheduleRefresh(const QString& expires_at);
  void EmitSession();

  backend::BackendClient* backend_client_ = nullptr;
  QTimer* refresh_timer_ = nullptr;
  QString homeserver_;
  QString user_id_;
  QString device_id_;
  QString access_token_;
  QString expires_at_;
  QString session_id_;
  bool request_in_flight_ = false;
  bool huddle_in_flight_ = false;
  bool has_session_ = false;
};

}  // namespace cppwiki::gui

#endif  // CPPWIKI_SRC_GUI_CHAT_BRIDGE_H_
