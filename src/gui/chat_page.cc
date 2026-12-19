#include "gui/chat_page.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollBar>
#include <QSplitter>
#include <QTextBrowser>
#include <QTextCursor>
#include <QVBoxLayout>
#include <utility>

namespace cppwiki::gui {

namespace {

auto PostHtml(const mattermost::MattermostPost& post) -> QString {
  const QString author =
      (post.user_id.isEmpty() ? QStringLiteral("unknown") : post.user_id).toHtmlEscaped();
  QString message = post.message.toHtmlEscaped();
  message.replace(QLatin1Char('\n'), QStringLiteral("<br>"));
  return QStringLiteral("<div><b>%1</b>: %2</div>").arg(author, message);
}

}  // namespace

ChatPage::ChatPage(QWidget* parent) : QWidget(parent) {
  setObjectName(QStringLiteral("chatPage"));
  setAttribute(Qt::WA_StyledBackground, true);
  client_ = new mattermost::MattermostClient(this);

  auto* root_layout = new QVBoxLayout(this);
  root_layout->setContentsMargins(12, 12, 12, 12);
  root_layout->setSpacing(8);

  auto* connect_row = new QHBoxLayout();
  auto* server_label = new QLabel(QStringLiteral("Server"), this);
  server_edit_ = new QLineEdit(this);
  server_edit_->setPlaceholderText(QStringLiteral("https://chat.example.com"));
  server_edit_->setClearButtonEnabled(true);
  auto* access_label = new QLabel(QStringLiteral("Access token"), this);
  access_edit_ = new QLineEdit(this);
  access_edit_->setEchoMode(QLineEdit::Password);
  access_edit_->setPlaceholderText(QStringLiteral("Personal access token"));
  connect_button_ = new QPushButton(QStringLiteral("Connect"), this);
  connect_row->addWidget(server_label);
  connect_row->addWidget(server_edit_, 1);
  connect_row->addWidget(access_label);
  connect_row->addWidget(access_edit_, 1);
  connect_row->addWidget(connect_button_);
  root_layout->addLayout(connect_row);

  status_label_ =
      new QLabel(QStringLiteral("Enter a Mattermost server URL and access token."), this);
  status_label_->setWordWrap(true);
  root_layout->addWidget(status_label_);

  auto* splitter = new QSplitter(Qt::Horizontal, this);
  channel_list_ = new QListWidget(splitter);
  channel_list_->setMaximumWidth(280);
  transcript_ = new QTextBrowser(splitter);
  transcript_->setOpenExternalLinks(false);
  transcript_->setReadOnly(true);
  splitter->addWidget(channel_list_);
  splitter->addWidget(transcript_);
  splitter->setStretchFactor(0, 0);
  splitter->setStretchFactor(1, 1);
  root_layout->addWidget(splitter, 1);

  auto* compose_row = new QHBoxLayout();
  message_edit_ = new QLineEdit(this);
  message_edit_->setPlaceholderText(QStringLiteral("Select a channel to start chatting"));
  message_edit_->setEnabled(false);
  send_button_ = new QPushButton(QStringLiteral("Send"), this);
  send_button_->setEnabled(false);
  compose_row->addWidget(message_edit_, 1);
  compose_row->addWidget(send_button_);
  root_layout->addLayout(compose_row);

  connect(connect_button_, &QPushButton::clicked, this, [this]() { Connect(); });
  connect(access_edit_, &QLineEdit::returnPressed, this, [this]() { Connect(); });
  connect(channel_list_, &QListWidget::currentItemChanged, this,
          [this](QListWidgetItem*, QListWidgetItem*) { OnChannelSelected(); });
  connect(message_edit_, &QLineEdit::returnPressed, this, [this]() { SendMessage(); });
  connect(send_button_, &QPushButton::clicked, this, [this]() { SendMessage(); });
}

ChatPage::~ChatPage() = default;

void ChatPage::SetStatus(const QString& message) {
  status_label_->setText(message);
}

void ChatPage::Connect() {
  const QString server = server_edit_->text().trimmed();
  const QString opaque = access_edit_->text().trimmed();
  if (server.isEmpty() || opaque.isEmpty()) {
    SetStatus(QStringLiteral("Enter the Mattermost server URL and access token."));
    return;
  }

  const std::uint64_t generation = ++connection_generation_;
  ++posts_generation_;
  selected_channel_id_.clear();
  seen_post_ids_.clear();
  channel_list_->clear();
  transcript_->clear();
  message_edit_->clear();
  message_edit_->setEnabled(false);
  send_button_->setEnabled(false);
  connect_button_->setEnabled(false);
  SetStatus(QStringLiteral("Connecting..."));

  // Field order: base_url, websocket_url, token. The websocket URL is derived from base_url.
  const mattermost::MattermostConfig config{server, QString(), opaque};
  client_->SetConfig(config);
  client_->SetRealtimeStateCallback([this, generation](bool connected, const QString& error) {
    if (generation != connection_generation_) {
      return;
    }
    if (!error.isEmpty()) {
      SetStatus(QStringLiteral("Chat connection error: %1").arg(error));
    } else if (connected) {
      SetStatus(QStringLiteral("Realtime connected"));
    }
  });
  client_->SetPostEventCallback([this, generation](const mattermost::MattermostPost& post) {
    if (generation != connection_generation_) {
      return;
    }
    if (!selected_channel_id_.isEmpty() && post.channel_id == selected_channel_id_) {
      AppendPost(post);
    }
  });
  client_->FetchCurrentUser([this, generation](bool ok, const mattermost::MattermostUser& user,
                                               const QString& error) {
    if (generation != connection_generation_) {
      return;
    }
    if (!ok) {
      SetStatus(QStringLiteral("Could not connect: %1").arg(error));
      connect_button_->setEnabled(true);
      return;
    }
    SetStatus(
        QStringLiteral("Connected as %1").arg(user.username.isEmpty() ? user.id : user.username));
    client_->ConnectRealtime();
    LoadTeams(generation);
  });
}

void ChatPage::LoadTeams(std::uint64_t generation) {
  client_->FetchTeams([this, generation](bool ok, const QVector<mattermost::MattermostTeam>& teams,
                                         const QString& error) {
    if (generation != connection_generation_) {
      return;
    }
    if (!ok) {
      SetStatus(QStringLiteral("Could not load teams: %1").arg(error));
      connect_button_->setEnabled(true);
      return;
    }
    if (teams.isEmpty()) {
      SetStatus(QStringLiteral("Connected, but no teams were found."));
      connect_button_->setEnabled(true);
      return;
    }
    LoadTeamChannels(generation, teams, 0);
  });
}

void ChatPage::LoadTeamChannels(std::uint64_t generation,
                                const QVector<mattermost::MattermostTeam>& teams, qsizetype index) {
  if (generation != connection_generation_) {
    return;
  }
  if (index >= teams.size()) {
    if (channel_list_->count() > 0 && channel_list_->currentItem() == nullptr) {
      channel_list_->setCurrentRow(0);
    }
    SetStatus(QStringLiteral("Connected - %1 channel(s) available").arg(channel_list_->count()));
    connect_button_->setEnabled(true);
    return;
  }

  const mattermost::MattermostTeam team = teams.at(index);
  client_->FetchChannels(team.id, [this, generation, teams, index, team](
                                      bool ok,
                                      const QVector<mattermost::MattermostChannel>& channels,
                                      const QString&) {
    if (generation != connection_generation_) {
      return;
    }
    if (ok) {
      const QString team_name = team.display_name.isEmpty() ? team.name : team.display_name;
      for (const auto& channel : channels) {
        const QString channel_name =
            channel.display_name.isEmpty() ? channel.name : channel.display_name;
        auto* item = new QListWidgetItem(QStringLiteral("%1 / %2").arg(team_name, channel_name));
        item->setData(Qt::UserRole, channel.id);
        item->setToolTip(QStringLiteral("%1 (#%2)").arg(channel.display_name, channel.name));
        channel_list_->addItem(item);
      }
    }
    LoadTeamChannels(generation, teams, index + 1);
  });
}

void ChatPage::OnChannelSelected() {
  QListWidgetItem* item = channel_list_->currentItem();
  if (item == nullptr) {
    return;
  }
  const QString channel_id = item->data(Qt::UserRole).toString();
  if (channel_id.isEmpty() || channel_id == selected_channel_id_) {
    return;
  }
  selected_channel_id_ = channel_id;
  message_edit_->setEnabled(true);
  send_button_->setEnabled(true);
  message_edit_->setPlaceholderText(QStringLiteral("Message %1").arg(item->text()));
  LoadPosts();
}

void ChatPage::LoadPosts() {
  if (selected_channel_id_.isEmpty()) {
    return;
  }
  const std::uint64_t generation = connection_generation_;
  const std::uint64_t posts_generation = ++posts_generation_;
  const QString channel_id = selected_channel_id_;
  transcript_->clear();
  seen_post_ids_.clear();
  client_->FetchPosts(
      channel_id, 0, 60,
      [this, generation, posts_generation, channel_id](
          bool ok, const QVector<mattermost::MattermostPost>& posts, const QString& error) {
        if (generation != connection_generation_ || posts_generation != posts_generation_ ||
            channel_id != selected_channel_id_) {
          return;
        }
        if (!ok) {
          SetStatus(QStringLiteral("Could not load messages: %1").arg(error));
          return;
        }
        for (qsizetype index = posts.size() - 1; index >= 0; --index) {
          AppendPost(posts.at(index));
        }
      });
}

void ChatPage::SendMessage() {
  const QString channel_id = selected_channel_id_;
  const QString text = message_edit_->text().trimmed();
  if (channel_id.isEmpty() || text.isEmpty()) {
    return;
  }
  const std::uint64_t generation = connection_generation_;
  send_button_->setEnabled(false);
  client_->SendPost(
      channel_id, text,
      [this, generation, channel_id, text](bool ok, const mattermost::MattermostPost& post,
                                           const QString& error) {
        if (generation != connection_generation_ || channel_id != selected_channel_id_) {
          send_button_->setEnabled(!selected_channel_id_.isEmpty());
          return;
        }
        send_button_->setEnabled(true);
        if (!ok) {
          SetStatus(QStringLiteral("Could not send message: %1").arg(error));
          return;
        }
        if (message_edit_->text().trimmed() == text) {
          message_edit_->clear();
        }
        AppendPost(post);
        message_edit_->setFocus();
      });
}

void ChatPage::AppendPost(const mattermost::MattermostPost& post) {
  if (!post.id.isEmpty()) {
    if (seen_post_ids_.contains(post.id)) {
      return;
    }
    seen_post_ids_.insert(post.id);
  }
  transcript_->moveCursor(QTextCursor::End);
  transcript_->insertHtml(PostHtml(post));
  transcript_->moveCursor(QTextCursor::End);
  transcript_->verticalScrollBar()->setValue(transcript_->verticalScrollBar()->maximum());
}

}  // namespace cppwiki::gui
