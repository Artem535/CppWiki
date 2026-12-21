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
class QScrollArea;
class QStackedWidget;
class QTextEdit;
class QVBoxLayout;

namespace Quotient {
class Connection;
class Room;
}  // namespace Quotient

namespace cppwiki::backend {
class BackendClient;
struct MatrixTokenResult;
}  // namespace cppwiki::backend

namespace cppwiki::gui {

// Matrix chat rail page built on libQuotient (issue #282): homeserver/login fallbacks, the
// CppWiki broker session, joined-room list, timeline and sending messages. This file now owns
// the native Qt/Qlementine messenger UI too (issue #296); MAS/OAuth2 + SSO, E2EE policy,
// files/voice messages and calls remain follow-ups. CppWiki uses Matrix as its only desktop
// chat transport.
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
  void InitializeUi();
  void BuildAuthView();
  void BuildChatView();
  void ShowAuthView();
  void ShowChatView();
  void RefreshRooms();
  void FilterRooms();
  void OnRoomSelected();
  void RenderCurrentRoom();
  void UpdateRoomHeader();
  void UpdateAccountLabel();
  void UpdateComposerState();
  void ClearMessageList();
  void RenderConversationPlaceholder(const QString& message);
  void ScrollToLatestMessage();
  void SendMessage();
  void SetStatus(const QString& message);
  [[nodiscard]] auto CurrentRoom() const -> Quotient::Room*;

  Quotient::Connection* connection_ = nullptr;
  QStackedWidget* view_stack_ = nullptr;
  QWidget* auth_view_ = nullptr;
  QWidget* chat_view_ = nullptr;
  QLineEdit* homeserver_edit_ = nullptr;
  QLineEdit* user_edit_ = nullptr;
  QLineEdit* password_edit_ = nullptr;
  QPushButton* connect_button_ = nullptr;
  QPushButton* sso_button_ = nullptr;
  QLabel* status_label_ = nullptr;
  QListWidget* room_list_ = nullptr;
  QLineEdit* room_search_ = nullptr;
  QLabel* room_empty_label_ = nullptr;
  QLabel* account_label_ = nullptr;
  QLabel* room_title_label_ = nullptr;
  QLabel* room_meta_label_ = nullptr;
  QScrollArea* message_scroll_ = nullptr;
  QWidget* message_container_ = nullptr;
  QVBoxLayout* message_layout_ = nullptr;
  QLabel* chat_status_label_ = nullptr;
  QTextEdit* message_edit_ = nullptr;
  QPushButton* send_button_ = nullptr;
  QString selected_room_id_;
  QList<QMetaObject::Connection> room_connections_;
  backend::BackendClient* backend_client_ = nullptr;
  bool ui_initialized_ = false;
  bool broker_request_in_flight_ = false;
  QString broker_session_id_;
  std::uint64_t connection_generation_ = 0;
};

}  // namespace cppwiki::gui

#endif  // CPPWIKI_SRC_GUI_MATRIX_CHAT_PAGE_H_
