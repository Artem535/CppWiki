#include "mattermost/mattermost_client.h"

#include <QAbstractSocket>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStringList>
#include <QWebSocket>
#include <algorithm>
#include <utility>

namespace cppwiki::mattermost {

namespace {

constexpr int kRequestTimeoutMs = 15000;

auto StringField(const QJsonObject& object, const char* key) -> QString {
  return object.value(QLatin1String(key)).toString();
}

auto ParseUser(const QJsonObject& object) -> MattermostUser {
  MattermostUser user;
  user.id = StringField(object, "id");
  user.username = StringField(object, "username");
  user.email = StringField(object, "email");
  return user;
}

auto ParseTeam(const QJsonObject& object) -> MattermostTeam {
  MattermostTeam team;
  team.id = StringField(object, "id");
  team.name = StringField(object, "name");
  team.display_name = StringField(object, "display_name");
  return team;
}

auto ParseChannel(const QJsonObject& object) -> MattermostChannel {
  MattermostChannel channel;
  channel.id = StringField(object, "id");
  channel.name = StringField(object, "name");
  channel.display_name = StringField(object, "display_name");
  channel.type = StringField(object, "type");
  channel.team_id = StringField(object, "team_id");
  return channel;
}

auto ParsePost(const QJsonObject& object) -> MattermostPost {
  MattermostPost post;
  post.id = StringField(object, "id");
  post.channel_id = StringField(object, "channel_id");
  post.user_id = StringField(object, "user_id");
  post.create_at = static_cast<qint64>(object.value(QLatin1String("create_at")).toDouble());
  post.message = StringField(object, "message");
  return post;
}

auto ServerError(const QJsonDocument& document, const QString& fallback) -> QString {
  if (document.isObject()) {
    const QString message = document.object().value(QLatin1String("message")).toString();
    if (!message.isEmpty()) {
      return message;
    }
  }
  return fallback;
}

}  // namespace

MattermostClient::MattermostClient(QObject* parent)
    : QObject(parent), network_(new QNetworkAccessManager(this)) {}

MattermostClient::~MattermostClient() {
  if (websocket_ != nullptr) {
    websocket_->close();
  }
}

auto MattermostClient::BuildWebSocketUrl(const MattermostConfig& config) -> QUrl {
  const QString explicit_url = config.websocket_url.trimmed();
  if (!explicit_url.isEmpty()) {
    return QUrl(explicit_url);
  }

  QUrl url(config.base_url.trimmed());
  if (!url.isValid() || url.host().isEmpty()) {
    return {};
  }
  const QString scheme = url.scheme().toLower();
  if (scheme == QStringLiteral("https")) {
    url.setScheme(QStringLiteral("wss"));
  } else if (scheme == QStringLiteral("http")) {
    url.setScheme(QStringLiteral("ws"));
  } else {
    return {};
  }

  QString path = url.path();
  while (path.endsWith(QLatin1Char('/'))) {
    path.chop(1);
  }
  url.setPath(path + QStringLiteral("/api/v4/websocket"));
  url.setQuery(QString());
  url.setFragment(QString());
  return url;
}

void MattermostClient::SetConfig(MattermostConfig config) {
  config.base_url = config.base_url.trimmed();
  config.websocket_url = config.websocket_url.trimmed();
  config.token = config.token.trimmed();
  if (websocket_ != nullptr && websocket_->state() != QAbstractSocket::UnconnectedState) {
    websocket_->close();
  }
  realtime_authenticated_ = false;
  config_ = std::move(config);
}

auto MattermostClient::Config() const -> const MattermostConfig& {
  return config_;
}

void MattermostClient::SetRealtimeStateCallback(RealtimeStateCallback callback) {
  realtime_state_callback_ = std::move(callback);
}

void MattermostClient::SetPostEventCallback(PostEventCallback callback) {
  post_event_callback_ = std::move(callback);
}

auto MattermostClient::MakeApiUrl(const QString& path) const -> QUrl {
  QUrl base(config_.base_url);
  if (!base.isValid() || base.host().isEmpty()) {
    return {};
  }
  const QString scheme = base.scheme().toLower();
  if (scheme != QStringLiteral("http") && scheme != QStringLiteral("https")) {
    return {};
  }

  QString base_path = base.path();
  while (base_path.endsWith(QLatin1Char('/'))) {
    base_path.chop(1);
  }

  const qsizetype query_pos = path.indexOf(QLatin1Char('?'));
  const QString path_part = query_pos < 0 ? path : path.left(query_pos);
  const QString query_part = query_pos < 0 ? QString() : path.mid(query_pos + 1);

  QString full_path = base_path + QStringLiteral("/api/v4");
  if (!path_part.startsWith(QLatin1Char('/'))) {
    full_path.append(QLatin1Char('/'));
  }
  full_path.append(path_part);

  base.setPath(full_path);
  base.setQuery(query_part);
  base.setFragment(QString());
  return base;
}

void MattermostClient::GetJson(const QString& path, JsonCallback callback) {
  if (config_.token.isEmpty()) {
    if (callback) {
      callback(false, QJsonValue(), QStringLiteral("Mattermost token is not configured"));
    }
    return;
  }
  const QUrl url = MakeApiUrl(path);
  if (!url.isValid()) {
    if (callback) {
      callback(false, QJsonValue(), QStringLiteral("Mattermost base URL is invalid"));
    }
    return;
  }

  QNetworkRequest request(url);
  request.setRawHeader(QByteArrayLiteral("Authorization"), "Bearer " + config_.token.toUtf8());
  request.setRawHeader(QByteArrayLiteral("Accept"), QByteArrayLiteral("application/json"));
  request.setTransferTimeout(kRequestTimeoutMs);
  FinishJson(network_->get(request), std::move(callback));
}

void MattermostClient::PostJson(const QString& path, const QJsonObject& body,
                                JsonCallback callback) {
  if (config_.token.isEmpty()) {
    if (callback) {
      callback(false, QJsonValue(), QStringLiteral("Mattermost token is not configured"));
    }
    return;
  }
  const QUrl url = MakeApiUrl(path);
  if (!url.isValid()) {
    if (callback) {
      callback(false, QJsonValue(), QStringLiteral("Mattermost base URL is invalid"));
    }
    return;
  }

  QNetworkRequest request(url);
  request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
  request.setRawHeader(QByteArrayLiteral("Authorization"), "Bearer " + config_.token.toUtf8());
  request.setRawHeader(QByteArrayLiteral("Accept"), QByteArrayLiteral("application/json"));
  request.setTransferTimeout(kRequestTimeoutMs);
  const QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
  FinishJson(network_->post(request, payload), std::move(callback));
}

void MattermostClient::FinishJson(QNetworkReply* reply, JsonCallback callback) {
  connect(reply, &QNetworkReply::finished, this, [reply, callback = std::move(callback)]() {
    reply->deleteLater();
    const int status_code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray payload = reply->readAll();
    QJsonParseError parse_error;
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parse_error);
    const bool parsed = parse_error.error == QJsonParseError::NoError;

    if (reply->error() != QNetworkReply::NoError) {
      const QString fallback = reply->errorString();
      if (callback) {
        callback(false, QJsonValue(), ServerError(document, fallback));
      }
      return;
    }
    if (status_code < 200 || status_code >= 300) {
      const QString fallback = QStringLiteral("HTTP %1").arg(status_code);
      if (callback) {
        callback(false, QJsonValue(), ServerError(document, fallback));
      }
      return;
    }
    if (!parsed) {
      if (callback) {
        callback(false, QJsonValue(),
                 QStringLiteral("Invalid JSON in Mattermost response: %1")
                     .arg(parse_error.errorString()));
      }
      return;
    }
    if (!callback) {
      return;
    }
    if (document.isObject()) {
      callback(true, QJsonValue(document.object()), QString());
    } else if (document.isArray()) {
      callback(true, QJsonValue(document.array()), QString());
    } else {
      callback(false, QJsonValue(), QStringLiteral("Unexpected JSON value in Mattermost response"));
    }
  });
}

void MattermostClient::FetchCurrentUser(UserCallback callback) {
  GetJson(QStringLiteral("/users/me"),
          [callback = std::move(callback)](bool ok, const QJsonValue& value, const QString& error) {
            if (!callback) {
              return;
            }
            if (!ok) {
              callback(false, {}, error);
              return;
            }
            if (!value.isObject()) {
              callback(false, {}, QStringLiteral("Mattermost returned a non-object user"));
              return;
            }
            const MattermostUser user = ParseUser(value.toObject());
            if (user.id.isEmpty()) {
              callback(false, {}, QStringLiteral("Mattermost returned a user without an id"));
              return;
            }
            callback(true, user, QString());
          });
}

void MattermostClient::FetchTeams(TeamsCallback callback) {
  GetJson(QStringLiteral("/users/me/teams"),
          [callback = std::move(callback)](bool ok, const QJsonValue& value, const QString& error) {
            if (!callback) {
              return;
            }
            if (!ok) {
              callback(false, {}, error);
              return;
            }
            if (!value.isArray()) {
              callback(false, {}, QStringLiteral("Mattermost returned a non-array team list"));
              return;
            }
            QVector<MattermostTeam> teams;
            const QJsonArray array = value.toArray();
            teams.reserve(array.size());
            for (const QJsonValue& entry : array) {
              if (entry.isObject()) {
                teams.append(ParseTeam(entry.toObject()));
              }
            }
            callback(true, teams, QString());
          });
}

void MattermostClient::FetchChannels(const QString& team_id, ChannelsCallback callback) {
  if (team_id.isEmpty()) {
    if (callback) {
      callback(false, {}, QStringLiteral("Team id is required"));
    }
    return;
  }
  GetJson(QStringLiteral("/users/me/teams/%1/channels").arg(team_id),
          [callback = std::move(callback)](bool ok, const QJsonValue& value, const QString& error) {
            if (!callback) {
              return;
            }
            if (!ok) {
              callback(false, {}, error);
              return;
            }
            if (!value.isArray()) {
              callback(false, {}, QStringLiteral("Mattermost returned a non-array channel list"));
              return;
            }
            QVector<MattermostChannel> channels;
            const QJsonArray array = value.toArray();
            channels.reserve(array.size());
            for (const QJsonValue& entry : array) {
              if (entry.isObject()) {
                channels.append(ParseChannel(entry.toObject()));
              }
            }
            callback(true, channels, QString());
          });
}

void MattermostClient::FetchPosts(const QString& channel_id, int page, int per_page,
                                  PostsCallback callback) {
  if (channel_id.isEmpty()) {
    if (callback) {
      callback(false, {}, QStringLiteral("Channel id is required"));
    }
    return;
  }
  if (page < 0) {
    page = 0;
  }
  if (per_page <= 0) {
    per_page = 60;
  }
  const QString path = QStringLiteral("/channels/%1/posts?page=%2&per_page=%3")
                           .arg(channel_id)
                           .arg(page)
                           .arg(per_page);
  GetJson(path, [callback = std::move(callback)](bool ok, const QJsonValue& value,
                                                 const QString& error) {
    if (!callback) {
      return;
    }
    if (!ok) {
      callback(false, {}, error);
      return;
    }
    if (!value.isObject()) {
      callback(false, {}, QStringLiteral("Mattermost returned a non-object post list"));
      return;
    }

    const QJsonObject object = value.toObject();
    const QJsonObject raw_posts = object.value(QLatin1String("posts")).toObject();
    const QJsonArray order = object.value(QLatin1String("order")).toArray();
    QVector<MattermostPost> posts;
    posts.reserve(order.size());
    for (const QJsonValue& entry : order) {
      const QString id = entry.toString();
      const QJsonValue post_value = raw_posts.value(id);
      if (post_value.isObject()) {
        posts.append(ParsePost(post_value.toObject()));
      }
    }
    if (posts.isEmpty() && !raw_posts.isEmpty()) {
      QStringList keys = raw_posts.keys();
      std::sort(keys.begin(), keys.end(), [&raw_posts](const QString& left, const QString& right) {
        const double left_time =
            raw_posts.value(left).toObject().value(QLatin1String("create_at")).toDouble();
        const double right_time =
            raw_posts.value(right).toObject().value(QLatin1String("create_at")).toDouble();
        return left_time < right_time;
      });
      for (const QString& key : keys) {
        posts.append(ParsePost(raw_posts.value(key).toObject()));
      }
    }
    callback(true, posts, QString());
  });
}

void MattermostClient::SendPost(const QString& channel_id, const QString& message,
                                PostCallback callback) {
  if (channel_id.isEmpty()) {
    if (callback) {
      callback(false, {}, QStringLiteral("Channel id is required"));
    }
    return;
  }
  QJsonObject body;
  body.insert(QStringLiteral("channel_id"), channel_id);
  body.insert(QStringLiteral("message"), message);
  PostJson(
      QStringLiteral("/posts"), body,
      [callback = std::move(callback)](bool ok, const QJsonValue& value, const QString& error) {
        if (!callback) {
          return;
        }
        if (!ok) {
          callback(false, {}, error);
          return;
        }
        if (!value.isObject()) {
          callback(false, {}, QStringLiteral("Mattermost returned a non-object post"));
          return;
        }
        const MattermostPost post = ParsePost(value.toObject());
        if (post.id.isEmpty()) {
          callback(false, {}, QStringLiteral("Mattermost returned a post without an id"));
          return;
        }
        callback(true, post, QString());
      });
}

void MattermostClient::ConnectRealtime() {
  if (websocket_ == nullptr) {
    websocket_ = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
    connect(websocket_, &QWebSocket::connected, this, [this]() { SendAuthenticationChallenge(); });
    connect(websocket_, &QWebSocket::textMessageReceived, this,
            [this](const QString& message) { HandleRealtimeMessage(message); });
    connect(websocket_, &QWebSocket::disconnected, this, [this]() {
      const bool was_authenticated = realtime_authenticated_;
      realtime_authenticated_ = false;
      if (was_authenticated) {
        EmitRealtimeState(false, QString());
      }
    });
    connect(websocket_, &QWebSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
      const QString error_text = websocket_ == nullptr ? QString() : websocket_->errorString();
      realtime_authenticated_ = false;
      EmitRealtimeState(false, error_text);
    });
  }

  if (config_.token.isEmpty()) {
    EmitRealtimeState(false, QStringLiteral("Mattermost token is not configured"));
    return;
  }
  const QUrl url = BuildWebSocketUrl(config_);
  if (!url.isValid()) {
    EmitRealtimeState(false, QStringLiteral("Mattermost WebSocket URL is invalid"));
    return;
  }
  if (websocket_->state() != QAbstractSocket::UnconnectedState) {
    websocket_->abort();
  }
  realtime_authenticated_ = false;
  next_seq_ = 0;
  websocket_->open(url);
}

void MattermostClient::DisconnectRealtime() {
  if (websocket_ != nullptr && websocket_->state() != QAbstractSocket::UnconnectedState) {
    websocket_->close();
  }
}

auto MattermostClient::IsRealtimeAuthenticated() const -> bool {
  return realtime_authenticated_;
}

void MattermostClient::SendAuthenticationChallenge() {
  if (websocket_ == nullptr) {
    return;
  }
  QJsonObject data;
  data.insert(QStringLiteral("token"), config_.token);
  QJsonObject message;
  message.insert(QStringLiteral("seq"), ++next_seq_);
  message.insert(QStringLiteral("action"), QStringLiteral("authentication_challenge"));
  message.insert(QStringLiteral("data"), data);
  websocket_->sendTextMessage(
      QString::fromUtf8(QJsonDocument(message).toJson(QJsonDocument::Compact)));
}

void MattermostClient::HandleRealtimeMessage(const QString& text) {
  QJsonParseError parse_error;
  const QJsonDocument document = QJsonDocument::fromJson(text.toUtf8(), &parse_error);
  if (parse_error.error != QJsonParseError::NoError || !document.isObject()) {
    return;
  }
  const QJsonObject object = document.object();

  const QString status = object.value(QLatin1String("status")).toString();
  if (status == QStringLiteral("OK")) {
    if (!realtime_authenticated_) {
      realtime_authenticated_ = true;
      EmitRealtimeState(true, QString());
    }
    return;
  }
  if (status == QStringLiteral("FAIL") || object.contains(QLatin1String("error"))) {
    QString error_text =
        object.value(QLatin1String("error")).toObject().value(QLatin1String("message")).toString();
    if (error_text.isEmpty()) {
      error_text = object.value(QLatin1String("error")).toString();
    }
    if (error_text.isEmpty()) {
      error_text = QStringLiteral("Mattermost WebSocket authentication failed");
    }
    realtime_authenticated_ = false;
    if (websocket_ != nullptr) {
      websocket_->close();
    }
    EmitRealtimeState(false, error_text);
    return;
  }

  if (object.value(QLatin1String("event")).toString() != QStringLiteral("posted")) {
    return;
  }
  const QJsonObject data = object.value(QLatin1String("data")).toObject();
  const QJsonValue post_value = data.value(QLatin1String("post"));
  QJsonObject post_object;
  if (post_value.isString()) {
    const QJsonDocument post_document = QJsonDocument::fromJson(post_value.toString().toUtf8());
    if (!post_document.isObject()) {
      return;
    }
    post_object = post_document.object();
  } else if (post_value.isObject()) {
    post_object = post_value.toObject();
  } else {
    return;
  }

  const MattermostPost post = ParsePost(post_object);
  if (post.id.isEmpty() && post.message.isEmpty()) {
    return;
  }
  if (post_event_callback_) {
    post_event_callback_(post);
  }
}

void MattermostClient::EmitRealtimeState(bool connected, const QString& error) {
  if (realtime_state_callback_) {
    realtime_state_callback_(connected, error);
  }
}

}  // namespace cppwiki::mattermost
