#ifndef CPPWIKI_SRC_MATTERMOST_MATTERMOST_CLIENT_H_
#define CPPWIKI_SRC_MATTERMOST_MATTERMOST_CLIENT_H_

#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QVector>
#include <cstdint>
#include <functional>

class QNetworkAccessManager;
class QNetworkReply;
class QWebSocket;

namespace cppwiki::mattermost {

struct MattermostConfig {
  // Server root, for example https://chat.example.com. The REST API lives under /api/v4.
  QString base_url;
  // Empty derives ws(s)://<base>/api/v4/websocket from base_url.
  QString websocket_url;
  // Personal access token; required for REST and realtime requests.
  QString token;
};

struct MattermostUser {
  QString id;
  QString username;
  QString email;
};

struct MattermostTeam {
  QString id;
  QString name;
  QString display_name;
};

struct MattermostChannel {
  QString id;
  QString name;
  QString display_name;
  QString type;
  QString team_id;
};

struct MattermostPost {
  QString id;
  QString channel_id;
  QString user_id;
  qint64 create_at = 0;
  QString message;
};

using UserCallback = std::function<void(bool ok, const MattermostUser& user, const QString& error)>;
using TeamsCallback =
    std::function<void(bool ok, const QVector<MattermostTeam>& teams, const QString& error)>;
using ChannelsCallback =
    std::function<void(bool ok, const QVector<MattermostChannel>& channels, const QString& error)>;
using PostsCallback =
    std::function<void(bool ok, const QVector<MattermostPost>& posts, const QString& error)>;
using PostCallback = std::function<void(bool ok, const MattermostPost& post, const QString& error)>;

using RealtimeStateCallback = std::function<void(bool connected, const QString& error)>;
using PostEventCallback = std::function<void(const MattermostPost& post)>;

// Minimal Mattermost REST v4 + WebSocket client (issue #278). It covers the calls a chat
// surface needs for a first slice: the current user, teams, channels, channel posts, sending a
// post and receiving `posted` websocket events. It deliberately knows nothing about the
// desktop shell, plugin host or persistence yet.
class MattermostClient final : public QObject {
 public:
  explicit MattermostClient(QObject* parent = nullptr);
  ~MattermostClient() override;

  MattermostClient(const MattermostClient&) = delete;
  auto operator=(const MattermostClient&) -> MattermostClient& = delete;

  void SetConfig(MattermostConfig config);
  [[nodiscard]] auto Config() const -> const MattermostConfig&;

  void SetRealtimeStateCallback(RealtimeStateCallback callback);
  void SetPostEventCallback(PostEventCallback callback);

  void FetchCurrentUser(UserCallback callback);
  void FetchTeams(TeamsCallback callback);
  void FetchChannels(const QString& team_id, ChannelsCallback callback);
  void FetchPosts(const QString& channel_id, int page, int per_page, PostsCallback callback);
  void SendPost(const QString& channel_id, const QString& message, PostCallback callback);

  // Opens <base>/api/v4/websocket, sends the authentication_challenge action and reports
  // success through the realtime state callback only after the server accepted the token.
  void ConnectRealtime();
  void DisconnectRealtime();
  [[nodiscard]] auto IsRealtimeAuthenticated() const -> bool;

  // Empty when base_url has an unsupported scheme or already-valid absolute websocket_url.
  [[nodiscard]] static auto BuildWebSocketUrl(const MattermostConfig& config) -> QUrl;

 private:
  using JsonCallback = std::function<void(bool ok, const QJsonValue& value, const QString& error)>;

  [[nodiscard]] auto MakeApiUrl(const QString& path) const -> QUrl;
  void GetJson(const QString& path, JsonCallback callback);
  void PostJson(const QString& path, const QJsonObject& body, JsonCallback callback);
  void FinishJson(QNetworkReply* reply, JsonCallback callback);
  void SendAuthenticationChallenge();
  void HandleRealtimeMessage(const QString& text);
  void EmitRealtimeState(bool connected, const QString& error);

  MattermostConfig config_;
  QNetworkAccessManager* network_ = nullptr;
  QWebSocket* websocket_ = nullptr;
  RealtimeStateCallback realtime_state_callback_;
  PostEventCallback post_event_callback_;
  qint64 next_seq_ = 0;
  bool realtime_authenticated_ = false;
};

}  // namespace cppwiki::mattermost

#endif  // CPPWIKI_SRC_MATTERMOST_MATTERMOST_CLIENT_H_
