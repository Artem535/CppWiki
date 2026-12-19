#ifndef CPPWIKI_SRC_GUI_CHAT_PAGE_H_
#define CPPWIKI_SRC_GUI_CHAT_PAGE_H_

#include <QSet>
#include <QString>
#include <QWidget>
#include <cstdint>

#include "mattermost/mattermost_client.h"

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTextBrowser;

namespace cppwiki::gui {

// Rail-mode chat surface (prototype, issue #278 follow-up): connects to a self-hosted
// Mattermost server with a manually entered URL and personal access token, lists channels,
// shows recent posts and sends messages. Server/token persistence, SSO and calls are still
// follow-ups; the client itself is the native REST v4 + WebSocket one from src/mattermost.
class ChatPage final : public QWidget {
 public:
  explicit ChatPage(QWidget* parent = nullptr);
  ~ChatPage() override;

  ChatPage(const ChatPage&) = delete;
  auto operator=(const ChatPage&) -> ChatPage& = delete;

 private:
  void Connect();
  void LoadTeams(std::uint64_t generation);
  void LoadTeamChannels(std::uint64_t generation, const QVector<mattermost::MattermostTeam>& teams,
                        qsizetype index);
  void OnChannelSelected();
  void LoadPosts();
  void SendMessage();
  void AppendPost(const mattermost::MattermostPost& post);
  void SetStatus(const QString& message);

  mattermost::MattermostClient* client_ = nullptr;
  QLineEdit* server_edit_ = nullptr;
  QLineEdit* access_edit_ = nullptr;
  QPushButton* connect_button_ = nullptr;
  QLabel* status_label_ = nullptr;
  QListWidget* channel_list_ = nullptr;
  QTextBrowser* transcript_ = nullptr;
  QLineEdit* message_edit_ = nullptr;
  QPushButton* send_button_ = nullptr;
  QString selected_channel_id_;
  QSet<QString> seen_post_ids_;
  std::uint64_t connection_generation_ = 0;
  std::uint64_t posts_generation_ = 0;
};

}  // namespace cppwiki::gui

#endif  // CPPWIKI_SRC_GUI_CHAT_PAGE_H_
