#include "gui/chat_bridge.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QPointer>
#include <QSettings>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <algorithm>
#include <limits>

#include "backend/backend_client.h"
#include "backend/huddle_result.h"
#include "backend/matrix_token_result.h"

namespace cppwiki::gui {

ChatBridge::ChatBridge(QObject* parent) : QObject(parent) {
  refresh_timer_ = new QTimer(this);
  refresh_timer_->setSingleShot(true);
  connect(refresh_timer_, &QTimer::timeout, this, [this]() { RequestSession(true); });
}

ChatBridge::~ChatBridge() = default;

void ChatBridge::SetBackendClient(backend::BackendClient* backend) {
  backend_client_ = backend;
  if (backend_client_ != nullptr && backend_client_->HasAccessToken() &&
      !backend_client_->BaseUrl().trimmed().isEmpty()) {
    RequestSession();
  }
}

auto ChatBridge::DeviceId() const -> QString {
  QSettings settings;
  QString device_id = settings.value(QStringLiteral("chat/matrixDeviceId")).toString();
  if (device_id.size() < 10) {
    device_id = QStringLiteral("cppwiki-") +
                QUuid::createUuid().toString(QUuid::WithoutBraces).remove(QLatin1Char('-'));
    settings.setValue(QStringLiteral("chat/matrixDeviceId"), device_id);
  }
  return device_id;
}

void ChatBridge::RequestSession(bool force) {
  if (backend_client_ == nullptr || request_in_flight_) {
    return;
  }
  if (!force && has_session_ && !access_token_.isEmpty()) {
    EmitSession();
    return;
  }
  if (!backend_client_->HasAccessToken() || backend_client_->BaseUrl().trimmed().isEmpty()) {
    if (!has_session_) {
      emit sessionFailed(
          QStringLiteral("CppWiki session is not available. Sign in to CppWiki to open Matrix."));
    }
    return;
  }

  request_in_flight_ = true;
  const QPointer<ChatBridge> self(this);
  backend_client_->RequestMatrixToken(
      DeviceId(), [self](bool ok, const backend::MatrixTokenResult& result, const QString& error) {
        if (self == nullptr) {
          return;
        }
        self->request_in_flight_ = false;
        if (!ok) {
          emit self->sessionFailed(
              QStringLiteral("Could not open Matrix from the CppWiki session: %1").arg(error));
          return;
        }
        self->ApplySession(result);
      });
}

void ChatBridge::requestSession() {
  RequestSession(false);
}

void ChatBridge::requestHuddle() {
  if (huddle_in_flight_) {
    return;
  }
  if (backend_client_ == nullptr || !backend_client_->HasAccessToken() ||
      backend_client_->BaseUrl().trimmed().isEmpty()) {
    emit huddleFailed(
        QStringLiteral("CppWiki session is not available. Sign in to CppWiki to start a Huddle."));
    return;
  }

  huddle_in_flight_ = true;
  const QPointer<ChatBridge> self(this);
  backend_client_->RequestHuddle(
      [self](bool ok, const backend::HuddleResult& result, const QString& error) {
        if (self == nullptr) {
          return;
        }
        self->huddle_in_flight_ = false;
        if (!ok) {
          emit self->huddleFailed(QStringLiteral("Could not start Huddle: %1").arg(error));
          return;
        }
        emit self->huddleReady(result.invitation_url, result.meeting_ref, result.scheduled_start,
                               result.scheduled_end);
      });
}

void ChatBridge::openHuddle(QString invitation_url) {
  const QUrl url(invitation_url.trimmed());
  if (!url.isValid() || url.scheme() != QStringLiteral("https") || url.host().isEmpty()) {
    emit huddleFailed(QStringLiteral("The Huddle invitation URL is not valid."));
    return;
  }
  if (!QDesktopServices::openUrl(url)) {
    emit huddleFailed(QStringLiteral("Could not open the Huddle in the system browser."));
  }
}

void ChatBridge::ApplySession(const backend::MatrixTokenResult& result) {
  const QUrl homeserver(result.homeserver_url);
  if (!homeserver.isValid() || homeserver.host().isEmpty() || result.user_id.isEmpty() ||
      result.device_id.isEmpty() || result.access_token.isEmpty()) {
    emit sessionFailed(
        QStringLiteral("The CppWiki backend returned an incomplete Matrix session."));
    return;
  }

  if (!session_id_.isEmpty() && session_id_ != result.session_id) {
    RevokeSession(session_id_);
  }
  session_id_ = result.session_id;
  if (session_id_.isEmpty()) {
    QSettings().remove(QStringLiteral("chat/matrixSessionId"));
  } else {
    QSettings().setValue(QStringLiteral("chat/matrixSessionId"), session_id_);
  }

  homeserver_ = result.homeserver_url;
  user_id_ = result.user_id;
  device_id_ = result.device_id;
  access_token_ = result.access_token;
  expires_at_ = result.expires_at;
  has_session_ = true;

  EmitSession();
  ScheduleRefresh(result.expires_at);
}

void ChatBridge::EmitSession() {
  emit sessionReady(homeserver_, user_id_, device_id_, access_token_, expires_at_, session_id_);
}

void ChatBridge::ScheduleRefresh(const QString& expires_at) {
  refresh_timer_->stop();
  if (expires_at.isEmpty()) {
    return;
  }
  const QDateTime expires = QDateTime::fromString(expires_at, Qt::ISODateWithMs);
  if (!expires.isValid()) {
    return;
  }
  const qint64 remaining = QDateTime::currentDateTimeUtc().msecsTo(expires);
  if (remaining <= 0) {
    return;
  }
  const qint64 delay = std::max<qint64>(1000, remaining - 60000);
  const auto delay_ms = static_cast<int>(std::min<qint64>(delay, std::numeric_limits<int>::max()));
  refresh_timer_->start(delay_ms);
}

void ChatBridge::HandleAuthTokenChanged(const QString& access_token) {
  if (!access_token.trimmed().isEmpty()) {
    RequestSession();
    return;
  }
  ClearSession();
}

void ChatBridge::ClearSession() {
  refresh_timer_->stop();
  const QString old_session = session_id_;
  session_id_.clear();
  QSettings().remove(QStringLiteral("chat/matrixSessionId"));
  RevokeSession(old_session);
  homeserver_.clear();
  user_id_.clear();
  device_id_.clear();
  access_token_.clear();
  expires_at_.clear();
  has_session_ = false;
  emit sessionCleared();
}

void ChatBridge::RevokeSession(const QString& session_id) {
  if (backend_client_ == nullptr || session_id.trimmed().isEmpty()) {
    return;
  }
  backend_client_->RevokeMatrixToken(session_id, [](bool, const QString&) {});
}

}  // namespace cppwiki::gui
