#include "gui/matrix_chat_page.h"

#include <Quotient/connection.h>
#include <Quotient/events/roommessageevent.h>
#include <Quotient/room.h>
#include <Quotient/roommember.h>
#include <Quotient/settings.h>
#include <qtkeychain/keychain.h>

#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStandardPaths>
#include <QTextBrowser>
#include <QTextCursor>
#include <QTimer>
#include <QUuid>
#include <QVBoxLayout>
#include <algorithm>
#include <limits>
#include <utility>

#include "backend/backend_client.h"

namespace cppwiki::gui {

MatrixChatPage::MatrixChatPage(QWidget* parent) : QWidget(parent) {
  setObjectName(QStringLiteral("matrixChatPage"));
  setAttribute(Qt::WA_StyledBackground, true);

  auto* root_layout = new QVBoxLayout(this);
  root_layout->setContentsMargins(12, 12, 12, 12);
  root_layout->setSpacing(8);

  auto* connect_row = new QHBoxLayout();
  auto* homeserver_label = new QLabel(QStringLiteral("Homeserver"), this);
  homeserver_edit_ = new QLineEdit(this);
  homeserver_edit_->setPlaceholderText(QStringLiteral("https://matrix.example.com"));
  homeserver_edit_->setClearButtonEnabled(true);
  auto* user_label = new QLabel(QStringLiteral("User ID"), this);
  user_edit_ = new QLineEdit(this);
  user_edit_->setPlaceholderText(QStringLiteral("@user:example.com"));
  auto* password_label = new QLabel(QStringLiteral("Password"), this);
  password_edit_ = new QLineEdit(this);
  password_edit_->setEchoMode(QLineEdit::Password);
  password_edit_->setPlaceholderText(QStringLiteral("Password"));
  connect_button_ = new QPushButton(QStringLiteral("Connect"), this);
  sso_button_ = new QPushButton(QStringLiteral("Sign in with SSO"), this);
  connect_row->addWidget(homeserver_label);
  connect_row->addWidget(homeserver_edit_, 1);
  connect_row->addWidget(user_label);
  connect_row->addWidget(user_edit_, 1);
  connect_row->addWidget(password_label);
  connect_row->addWidget(password_edit_, 1);
  connect_row->addWidget(connect_button_);
  connect_row->addWidget(sso_button_);
  root_layout->addLayout(connect_row);

  status_label_ = new QLabel(
      QStringLiteral("Enter a Matrix homeserver + user id + password, or use Sign in with SSO "
                     "and finish the login in your browser."),
      this);
  status_label_->setWordWrap(true);
  root_layout->addWidget(status_label_);

  auto* splitter = new QSplitter(Qt::Horizontal, this);
  room_list_ = new QListWidget(splitter);
  room_list_->setMaximumWidth(280);
  transcript_ = new QTextBrowser(splitter);
  transcript_->setOpenExternalLinks(false);
  transcript_->setReadOnly(true);
  splitter->addWidget(room_list_);
  splitter->addWidget(transcript_);
  splitter->setStretchFactor(0, 0);
  splitter->setStretchFactor(1, 1);
  root_layout->addWidget(splitter, 1);

  auto* compose_row = new QHBoxLayout();
  message_edit_ = new QLineEdit(this);
  message_edit_->setPlaceholderText(QStringLiteral("Select a room to start chatting"));
  message_edit_->setEnabled(false);
  send_button_ = new QPushButton(QStringLiteral("Send"), this);
  send_button_->setEnabled(false);
  compose_row->addWidget(message_edit_, 1);
  compose_row->addWidget(send_button_);
  root_layout->addLayout(compose_row);

  connect(connect_button_, &QPushButton::clicked, this, [this]() { Connect(); });
  connect(sso_button_, &QPushButton::clicked, this, [this]() { ConnectWithSso(); });
  connect(password_edit_, &QLineEdit::returnPressed, this, [this]() { Connect(); });
  connect(room_list_, &QListWidget::currentItemChanged, this,
          [this](QListWidgetItem*, QListWidgetItem*) { OnRoomSelected(); });
  connect(message_edit_, &QLineEdit::returnPressed, this, [this]() { SendMessage(); });
  connect(send_button_, &QPushButton::clicked, this, [this]() { SendMessage(); });

  RestoreSession();
}

MatrixChatPage::~MatrixChatPage() {
  if (connection_ != nullptr) {
    connection_->stopSync();
  }
}

void MatrixChatPage::SetBackendClient(backend::BackendClient* backend) {
  backend_client_ = backend;
  if (backend_client_ != nullptr && backend_client_->HasAccessToken() &&
      !backend_client_->BaseUrl().trimmed().isEmpty()) {
    RequestBrokerToken();
  }
}

auto MatrixChatPage::DeviceId() const -> QString {
  QSettings settings;
  QString device_id = settings.value(QStringLiteral("chat/matrixDeviceId")).toString();
  if (device_id.size() < 10) {
    device_id = QStringLiteral("cppwiki-") +
                QUuid::createUuid().toString(QUuid::WithoutBraces).remove(QLatin1Char('-'));
    settings.setValue(QStringLiteral("chat/matrixDeviceId"), device_id);
  }
  return device_id;
}

void MatrixChatPage::RequestBrokerToken(bool force) {
  if (backend_client_ == nullptr || broker_request_in_flight_) {
    return;
  }
  if (!force && connection_ != nullptr && connection_->isLoggedIn()) {
    return;
  }
  if (!backend_client_->HasAccessToken() || backend_client_->BaseUrl().trimmed().isEmpty()) {
    return;
  }

  broker_request_in_flight_ = true;
  backend_client_->RequestMatrixToken(
      DeviceId(), [this](bool ok, const backend::MatrixTokenResult& result, const QString& error) {
        broker_request_in_flight_ = false;
        if (!ok) {
          SetStatus(
              QStringLiteral("Could not open Matrix chat from the CppWiki session: %1").arg(error));
          return;
        }
        ApplyBrokerToken(result);
      });
}

void MatrixChatPage::HandleAuthTokenChanged(const QString& access_token) {
  if (!access_token.trimmed().isEmpty()) {
    RequestBrokerToken();
    return;
  }

  const QString session_id = broker_session_id_;
  broker_session_id_.clear();
  QSettings().remove(QStringLiteral("chat/matrixSessionId"));
  RevokeBrokerSession(session_id);

  const QString user_id =
      connection_ != nullptr ? connection_->userId() : user_edit_->text().trimmed();
  const QString device_id = connection_ != nullptr ? connection_->deviceId()
                                                   : Quotient::AccountSettings(user_id).deviceId();
  ++connection_generation_;
  if (connection_ != nullptr) {
    DisconnectConnection();
  } else {
    CleanupLocalAccount(user_id, device_id);
  }
  ResetForConnect();
  SetStatus(QStringLiteral("Signed out of CppWiki; Matrix chat is disconnected."));
}

void MatrixChatPage::RevokeBrokerSession(const QString& session_id) {
  if (session_id.trimmed().isEmpty() || backend_client_ == nullptr) {
    return;
  }
  backend_client_->RevokeMatrixToken(session_id, [](bool, const QString&) {});
}

void MatrixChatPage::DisconnectConnection() {
  Quotient::Connection* active = connection_;
  connection_ = nullptr;
  if (active == nullptr) {
    return;
  }
  if (!active->isLoggedIn()) {
    const QString user_id = active->userId();
    const QString device_id = active->deviceId();
    active->deleteLater();
    CleanupLocalAccount(user_id, device_id);
    return;
  }

  // libQuotient's logout() calls Matrix /logout and removes the keychain entry, the account
  // settings and the local database. If the token has already been revoked server-side it
  // treats the Unauthorized response as a successful logout; on a real failure the future is
  // cancelled and we still clear local state so a stale session cannot be restored.
  auto* watcher = new QFutureWatcher<void>(this);
  connect(watcher, &QFutureWatcher<void>::finished, this, [this, active, watcher]() {
    if (watcher->isCanceled()) {
      CleanupLocalAccount(active->userId(), active->deviceId());
      active->deleteLater();
    }
    watcher->deleteLater();
  });
  watcher->setFuture(active->logout());
}

void MatrixChatPage::CleanupLocalAccount(const QString& user_id, const QString& device_id) {
  if (user_id.isEmpty()) {
    return;
  }
  const auto delete_keychain_entry = [](const QString& key) {
    auto* job = new QKeychain::DeletePasswordJob(qAppName());
    job->setAutoDelete(true);
    job->setKey(key);
    job->start();
  };
  delete_keychain_entry(user_id);
  delete_keychain_entry(user_id + QStringLiteral("-Pickle"));

  Quotient::AccountSettingsGroup accounts;
  accounts.remove(user_id);

  if (!device_id.isEmpty()) {
    QString mxid_for_db = user_id;
    mxid_for_db.replace(QLatin1Char(':'), QLatin1Char('_'));
    const QString database_dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
                                 QLatin1Char('/') + mxid_for_db + QLatin1Char('/') + device_id;
    QDir(database_dir).removeRecursively();
  }
}

void MatrixChatPage::ApplyBrokerToken(const backend::MatrixTokenResult& result) {
  const QUrl homeserver(result.homeserver_url);
  if (!homeserver.isValid() || homeserver.host().isEmpty() || result.user_id.isEmpty() ||
      result.device_id.isEmpty() || result.access_token.isEmpty()) {
    SetStatus(QStringLiteral("The CppWiki backend returned an incomplete Matrix session."));
    return;
  }
  homeserver_edit_->setText(result.homeserver_url);
  user_edit_->setText(result.user_id);
  password_edit_->clear();
  if (!broker_session_id_.isEmpty() && broker_session_id_ != result.session_id) {
    RevokeBrokerSession(broker_session_id_);
  }
  broker_session_id_ = result.session_id;
  if (broker_session_id_.isEmpty()) {
    QSettings().remove(QStringLiteral("chat/matrixSessionId"));
  } else {
    QSettings().setValue(QStringLiteral("chat/matrixSessionId"), broker_session_id_);
  }
  const std::uint64_t generation = ++connection_generation_;
  SetStatus(QStringLiteral("Connecting with the CppWiki session..."));
  ResetForConnect();
  auto* active = CreateConnection(generation, homeserver);
  active->assumeIdentity(result.user_id, result.device_id, result.access_token);

  if (!result.expires_at.isEmpty()) {
    const QDateTime expires = QDateTime::fromString(result.expires_at, Qt::ISODateWithMs);
    if (expires.isValid()) {
      const qint64 remaining = QDateTime::currentDateTimeUtc().msecsTo(expires);
      if (remaining > 0) {
        const qint64 delay = std::max<qint64>(1000, remaining - 60000);
        const auto delay_ms =
            static_cast<int>(std::min<qint64>(delay, std::numeric_limits<int>::max()));
        QTimer::singleShot(delay_ms, this, [this, generation]() {
          if (generation == connection_generation_) {
            RequestBrokerToken(true);
          }
        });
      }
    }
  }
}

void MatrixChatPage::SetStatus(const QString& message) {
  status_label_->setText(message);
}

void MatrixChatPage::RestoreSession() {
  Quotient::AccountSettingsGroup accounts;
  const QStringList account_names = accounts.accountNames();
  if (account_names.isEmpty()) {
    return;
  }
  Quotient::AccountSettings account(account_names.first());
  const QUrl homeserver = account.homeserver();
  const QString user_id = account.userId();
  const QString device_id = account.deviceId();
  broker_session_id_ = QSettings().value(QStringLiteral("chat/matrixSessionId")).toString();
  if (homeserver.isEmpty() || user_id.isEmpty() || device_id.isEmpty()) {
    return;
  }

  auto* job = new QKeychain::ReadPasswordJob(qAppName(), this);
  job->setKey(user_id);
  connect(job, &QKeychain::Job::finished, this, [this, job, homeserver, user_id, device_id]() {
    if (job->error() != QKeychain::Error::NoError) {
      return;
    }
    const QString access = QString::fromUtf8(job->binaryData());
    if (access.isEmpty()) {
      return;
    }
    if (broker_request_in_flight_ || connection_ != nullptr ||
        (backend_client_ != nullptr && backend_client_->HasAccessToken())) {
      // The CppWiki session owns the Matrix identity; do not let a manual session saved in
      // the keychain override the brokered one.
      return;
    }
    homeserver_edit_->setText(homeserver.toString());
    user_edit_->setText(user_id);
    const std::uint64_t generation = ++connection_generation_;
    SetStatus(QStringLiteral("Restoring Matrix session..."));
    ResetForConnect();
    auto* active = CreateConnection(generation, homeserver);
    active->assumeIdentity(user_id, device_id, access);
  });
  job->start();
}

void MatrixChatPage::ResetForConnect() {
  connect_button_->setEnabled(false);
  sso_button_->setEnabled(false);
  selected_room_id_.clear();
  for (const auto& room_connection : room_connections_) {
    QObject::disconnect(room_connection);
  }
  room_connections_.clear();
  {
    const QSignalBlocker blocker(room_list_);
    room_list_->clear();
  }
  transcript_->clear();
  message_edit_->clear();
  message_edit_->setEnabled(false);
  message_edit_->setPlaceholderText(QStringLiteral("Select a room to start chatting"));
  send_button_->setEnabled(false);
  if (connection_ != nullptr) {
    connection_->stopSync();
    connection_->deleteLater();
    connection_ = nullptr;
  }
}

auto MatrixChatPage::CreateConnection(std::uint64_t generation, const QUrl& homeserver)
    -> Quotient::Connection* {
  connection_ = homeserver.isValid() && !homeserver.host().isEmpty()
                    ? new Quotient::Connection(homeserver, this)
                    : new Quotient::Connection(this);
  auto* active = connection_;
  connect(active, &Quotient::Connection::connected, this, [this, generation, active]() {
    if (generation != connection_generation_ || active != connection_) {
      return;
    }
    SetStatus(QStringLiteral("Connected as %1").arg(active->userId()));
    password_edit_->clear();
    Quotient::AccountSettings account(active->userId());
    account.setHomeserver(active->homeserver());
    account.setDeviceId(active->deviceId());
    account.setDeviceName(QStringLiteral("CppWiki"));
    account.setKeepLoggedIn(true);
    active->syncLoop(1000);
  });
  connect(active, &Quotient::Connection::loginError, this,
          [this, generation, active](const QString& message, const QString&) {
            if (generation != connection_generation_ || active != connection_) {
              return;
            }
            SetStatus(QStringLiteral("Matrix login failed: %1").arg(message));
            connect_button_->setEnabled(true);
            sso_button_->setEnabled(true);
          });
  connect(active, &Quotient::Connection::resolveError, this,
          [this, generation, active](const QString& error) {
            if (generation != connection_generation_ || active != connection_) {
              return;
            }
            SetStatus(QStringLiteral("Could not resolve the Matrix homeserver: %1").arg(error));
            connect_button_->setEnabled(true);
            sso_button_->setEnabled(true);
          });
  connect(active, &Quotient::Connection::syncError, this,
          [this, generation, active](const QString& message, const QString&) {
            if (generation != connection_generation_ || active != connection_) {
              return;
            }
            SetStatus(QStringLiteral("Matrix sync failed: %1").arg(message));
            connect_button_->setEnabled(true);
            sso_button_->setEnabled(true);
          });
  connect(active, &Quotient::Connection::syncDone, this, [this, generation, active]() {
    if (generation != connection_generation_ || active != connection_) {
      return;
    }
    RefreshRooms();
  });
  return active;
}

void MatrixChatPage::Connect() {
  const QString homeserver_text = homeserver_edit_->text().trimmed();
  const QString user = user_edit_->text().trimmed();
  const QString credential = password_edit_->text();
  if (homeserver_text.isEmpty() || user.isEmpty() || credential.isEmpty()) {
    SetStatus(QStringLiteral("Enter the Matrix homeserver URL, user id and password."));
    return;
  }
  const QUrl homeserver(homeserver_text);
  if (!homeserver.isValid() || homeserver.host().isEmpty()) {
    SetStatus(
        QStringLiteral("Enter a valid homeserver URL, for example "
                       "https://matrix.example.com."));
    return;
  }

  const std::uint64_t generation = ++connection_generation_;
  SetStatus(QStringLiteral("Connecting..."));
  ResetForConnect();
  auto* active = CreateConnection(generation, homeserver);
  active->setHomeserver(homeserver)
      .then([this, generation, active, user, credential](const QList<Quotient::LoginFlow>&) {
        if (generation != connection_generation_ || active != connection_) {
          return;
        }
        active->loginWithPassword(user, credential, QStringLiteral("CppWiki"));
      });
}

void MatrixChatPage::ConnectWithSso() {
  const QString homeserver_text = homeserver_edit_->text().trimmed();
  if (homeserver_text.isEmpty()) {
    SetStatus(QStringLiteral("Enter the Matrix homeserver URL first."));
    return;
  }
  const QUrl homeserver(homeserver_text);
  if (!homeserver.isValid() || homeserver.host().isEmpty()) {
    SetStatus(
        QStringLiteral("Enter a valid homeserver URL, for example "
                       "https://matrix.example.com."));
    return;
  }

  const std::uint64_t generation = ++connection_generation_;
  SetStatus(QStringLiteral("Opening SSO sign-in in the system browser..."));
  ResetForConnect();
  auto* active = CreateConnection(generation, homeserver);
  active->setHomeserver(homeserver);
  Quotient::SsoSession* session = active->prepareForSso(QStringLiteral("CppWiki"));
  if (!QDesktopServices::openUrl(session->ssoUrl())) {
    SetStatus(QStringLiteral("Could not open the SSO URL in the system browser."));
    active->deleteLater();
    connection_ = nullptr;
    connect_button_->setEnabled(true);
    sso_button_->setEnabled(true);
    return;
  }
}

void MatrixChatPage::RefreshRooms() {
  if (connection_ == nullptr) {
    return;
  }
  const QString previous = selected_room_id_;
  qsizetype restore_row = -1;
  {
    const QSignalBlocker blocker(room_list_);
    room_list_->clear();
    const auto rooms = connection_->allRooms();
    for (Quotient::Room* room : rooms) {
      if (room == nullptr) {
        continue;
      }
      const QString display = room->displayName().isEmpty() ? room->id() : room->displayName();
      auto* item = new QListWidgetItem(display);
      item->setData(Qt::UserRole, room->id());
      item->setToolTip(room->id());
      room_list_->addItem(item);
      if (room->id() == previous) {
        restore_row = room_list_->count() - 1;
      }
    }
    if (restore_row >= 0) {
      room_list_->setCurrentRow(static_cast<int>(restore_row));
    } else if (room_list_->count() > 0) {
      room_list_->setCurrentRow(0);
    }
  }

  if (room_list_->count() == 0) {
    selected_room_id_.clear();
    message_edit_->setEnabled(false);
    send_button_->setEnabled(false);
    for (const auto& room_connection : room_connections_) {
      QObject::disconnect(room_connection);
    }
    room_connections_.clear();
    RenderCurrentRoom();
    return;
  }
  OnRoomSelected();
}

auto MatrixChatPage::CurrentRoom() const -> Quotient::Room* {
  if (connection_ == nullptr || selected_room_id_.isEmpty()) {
    return nullptr;
  }
  return connection_->room(selected_room_id_);
}

void MatrixChatPage::OnRoomSelected() {
  QListWidgetItem* item = room_list_->currentItem();
  if (item == nullptr) {
    return;
  }
  const QString room_id = item->data(Qt::UserRole).toString();
  if (room_id != selected_room_id_) {
    selected_room_id_ = room_id;
    for (const auto& room_connection : room_connections_) {
      QObject::disconnect(room_connection);
    }
    room_connections_.clear();
    Quotient::Room* room = connection_ == nullptr ? nullptr : connection_->room(room_id);
    if (room != nullptr) {
      room_connections_.append(connect(
          room, &Quotient::Room::changed, this,
          [this](Quotient::Room::Changes) { RenderCurrentRoom(); }, Qt::QueuedConnection));
      room_connections_.append(connect(
          room, &Quotient::Room::pendingEventAdded, this,
          [this](const Quotient::RoomEvent*) { RenderCurrentRoom(); }, Qt::QueuedConnection));
      room_connections_.append(connect(
          room, &Quotient::Room::pendingEventMerged, this, [this]() { RenderCurrentRoom(); },
          Qt::QueuedConnection));
    }
  }
  message_edit_->setEnabled(true);
  send_button_->setEnabled(true);
  message_edit_->setPlaceholderText(QStringLiteral("Message %1").arg(item->text()));
  RenderCurrentRoom();
}

void MatrixChatPage::RenderCurrentRoom() {
  Quotient::Room* room = CurrentRoom();
  transcript_->clear();
  if (room == nullptr) {
    return;
  }

  const auto append_event = [this, room](const Quotient::RoomEvent* event) {
    const auto* message = Quotient::eventCast<const Quotient::RoomMessageEvent>(event);
    if (message == nullptr) {
      return;
    }
    QString author = room->member(message->senderId()).displayName();
    if (author.isEmpty()) {
      author = message->senderId();
    }
    QString body = message->plainBody().toHtmlEscaped();
    body.replace(QLatin1Char('\n'), QStringLiteral("<br>"));
    transcript_->moveCursor(QTextCursor::End);
    transcript_->insertHtml(
        QStringLiteral("<div><b>%1</b>: %2</div>").arg(author.toHtmlEscaped(), body));
    transcript_->moveCursor(QTextCursor::End);
  };

  for (const auto& item : room->messageEvents()) {
    append_event(item.event());
  }
  for (const auto& item : room->pendingEvents()) {
    append_event(item.event());
  }
  transcript_->verticalScrollBar()->setValue(transcript_->verticalScrollBar()->maximum());
}

void MatrixChatPage::SendMessage() {
  Quotient::Room* room = CurrentRoom();
  const QString text = message_edit_->text().trimmed();
  if (room == nullptr || text.isEmpty()) {
    return;
  }
  room->postText(text);
  message_edit_->clear();
  message_edit_->setFocus();
}

}  // namespace cppwiki::gui
