#ifndef CPPWIKI_SRC_GUI_MATRIX_CHAT_PAGE_H_
#define CPPWIKI_SRC_GUI_MATRIX_CHAT_PAGE_H_

#include <QList>
#include <QMetaObject>
#include <QString>
#include <QUrl>
#include <QWidget>
#include <cstdint>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTextBrowser;

namespace Quotient {
class Connection;
class Room;
}  // namespace Quotient

namespace cppwiki::backend {
class BackendClient;
struct MatrixTokenResult;
}  // namespace cppwiki::backend

namespace cppwiki::gui {

// Matrix chat rail page built on libQuotient (issue #282). First slice: homeserver + user id +
// password login, joined-room list, timeline and sending text messages. MAS/OAuth2 + SSO,
// E2EE policy, files/voice messages and calls are follow-ups; the default build keeps the
// The native Matrix chat page. CppWiki uses Matrix as its only desktop chat transport.
class MatrixChatPage final : public QWidget {
 public:
  explicit MatrixChatPage(QWidget* parent = nullptr);
  ~MatrixChatPage() override;

  MatrixChatPage(const MatrixChatPage&) = delete;
  auto operator=(const MatrixChatPage&) -> MatrixChatPage& = delete;

  // Enables the "CppWiki session -> Matrix token" path: when the CppWiki backend has an
  // authenticated session, RequestBrokerToken() asks it for a Matrix token and immediately
  // assumes that identity. The manual password / SSO controls remain as fallbacks.
  void SetBackendClient(backend::BackendClient* backend);
  void RequestBrokerToken(bool force = false);
  void HandleAuthTokenChanged(const QString& access_token);

 private:
  void Connect();
  void ConnectWithSso();
  void RestoreSession();
  void ApplyBrokerToken(const backend::MatrixTokenResult& result);
  void RevokeBrokerSession(const QString& session_id);
  void DisconnectConnection();
  void CleanupLocalAccount(const QString& user_id, const QString& device_id);
  [[nodiscard]] auto DeviceId() const -> QString;
  void ResetForConnect();
  auto CreateConnection(std::uint64_t generation, const QUrl& homeserver = {})
      -> Quotient::Connection*;
  void RefreshRooms();
  void OnRoomSelected();
  void RenderCurrentRoom();
  void SendMessage();
  void SetStatus(const QString& message);
  [[nodiscard]] auto CurrentRoom() const -> Quotient::Room*;

  Quotient::Connection* connection_ = nullptr;
  QLineEdit* homeserver_edit_ = nullptr;
  QLineEdit* user_edit_ = nullptr;
  QLineEdit* password_edit_ = nullptr;
  QPushButton* connect_button_ = nullptr;
  QPushButton* sso_button_ = nullptr;
  QLabel* status_label_ = nullptr;
  QListWidget* room_list_ = nullptr;
  QTextBrowser* transcript_ = nullptr;
  QLineEdit* message_edit_ = nullptr;
  QPushButton* send_button_ = nullptr;
  QString selected_room_id_;
  QList<QMetaObject::Connection> room_connections_;
  backend::BackendClient* backend_client_ = nullptr;
  bool broker_request_in_flight_ = false;
  QString broker_session_id_;
  std::uint64_t connection_generation_ = 0;
};

}  // namespace cppwiki::gui

#endif  // CPPWIKI_SRC_GUI_MATRIX_CHAT_PAGE_H_
