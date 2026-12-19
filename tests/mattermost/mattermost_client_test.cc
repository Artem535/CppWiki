#include "mattermost/mattermost_client.h"

#include <spdlog/spdlog.h>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QVector>
#include <QWebSocket>
#include <QWebSocketServer>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace {

using namespace cppwiki::mattermost;

auto Require(bool condition, const std::string& message) -> void {
  if (!condition) {
    spdlog::error("FAIL: {}", message);
    std::exit(EXIT_FAILURE);
  }
}

auto WaitUntil(const std::function<bool()>& predicate, int timeout_ms = 5000) -> bool {
  QElapsedTimer timer;
  timer.start();
  while (!predicate()) {
    if (timer.elapsed() > timeout_ms) {
      return false;
    }
    QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    QThread::msleep(2);
  }
  return true;
}

struct HttpRequest {
  QString method;
  QString path;
  QMap<QString, QString> headers;
  QByteArray body;
};

struct HttpResponse {
  int status = 200;
  QString content_type = QStringLiteral("application/json");
  QByteArray body;
};

using HttpHandler = std::function<HttpResponse(const HttpRequest&)>;

auto JsonResponse(int status, const QByteArray& body) -> HttpResponse {
  return HttpResponse{status, QStringLiteral("application/json"), body};
}

auto ReasonPhrase(int status) -> QByteArray {
  if (status == 200) {
    return QByteArrayLiteral("OK");
  }
  if (status == 201) {
    return QByteArrayLiteral("Created");
  }
  if (status == 400) {
    return QByteArrayLiteral("Bad Request");
  }
  if (status == 401) {
    return QByteArrayLiteral("Unauthorized");
  }
  if (status == 404) {
    return QByteArrayLiteral("Not Found");
  }
  return QByteArrayLiteral("OK");
}

// Minimal HTTP/1.1 stub for the REST v4 calls. Each connection serves one request and
// responds with Connection: close, so the client's keep-alive reuse cannot hide a parsing bug.
class RestStub final : public QObject {
 public:
  explicit RestStub(QObject* parent = nullptr) : QObject(parent) {
    if (!server_.listen(QHostAddress::LocalHost, 0)) {
      spdlog::error("FAIL: REST stub cannot listen");
      std::exit(EXIT_FAILURE);
    }
    connect(&server_, &QTcpServer::newConnection, this, &RestStub::OnConnection);
  }

  auto Url() const -> QUrl {
    return QUrl(QStringLiteral("http://127.0.0.1:%1").arg(server_.serverPort()));
  }

  HttpHandler handler;
  QVector<HttpRequest> requests;

 private:
  struct ConnectionState {
    QByteArray buffer;
    bool handled = false;
  };

  void OnConnection() {
    while (QTcpSocket* socket = server_.nextPendingConnection()) {
      auto state = std::make_shared<ConnectionState>();
      connect(socket, &QTcpSocket::readyRead, this,
              [this, socket, state]() { OnReadyRead(socket, state); });
      connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    }
  }

  void OnReadyRead(QTcpSocket* socket, const std::shared_ptr<ConnectionState>& state) {
    if (state->handled) {
      return;
    }
    state->buffer.append(socket->readAll());
    const qsizetype header_end = state->buffer.indexOf("\r\n\r\n");
    if (header_end < 0) {
      return;
    }

    const QByteArray head = state->buffer.left(header_end);
    const QList<QByteArray> lines = head.split('\n');
    if (lines.isEmpty()) {
      state->handled = true;
      socket->disconnectFromHost();
      return;
    }
    const QList<QByteArray> request_line = lines.at(0).trimmed().split(' ');
    if (request_line.size() < 2) {
      state->handled = true;
      socket->disconnectFromHost();
      return;
    }

    HttpRequest request;
    request.method = QString::fromLatin1(request_line.at(0));
    request.path = QString::fromUtf8(request_line.at(1));
    for (qsizetype i = 1; i < lines.size(); ++i) {
      const QByteArray line = lines.at(i).trimmed();
      const qsizetype colon = line.indexOf(':');
      if (colon <= 0) {
        continue;
      }
      const QString key = QString::fromLatin1(line.left(colon).trimmed()).toLower();
      const QString value = QString::fromLatin1(line.mid(colon + 1).trimmed());
      request.headers.insert(key, value);
    }

    const qsizetype content_length =
        request.headers.value(QStringLiteral("content-length")).toLongLong();
    const qsizetype body_start = header_end + 4;
    if (state->buffer.size() < body_start + content_length) {
      return;
    }
    state->handled = true;
    request.body = state->buffer.mid(body_start, content_length);
    requests.append(request);

    const HttpResponse response =
        handler ? handler(request) : JsonResponse(404, QByteArrayLiteral("{}"));

    QByteArray payload = QByteArrayLiteral("HTTP/1.1 ");
    payload.append(QByteArray::number(response.status));
    payload.append(' ');
    payload.append(ReasonPhrase(response.status));
    payload.append(QByteArrayLiteral("\r\nContent-Type: "));
    payload.append(response.content_type.toUtf8());
    payload.append(QByteArrayLiteral("\r\nContent-Length: "));
    payload.append(QByteArray::number(response.body.size()));
    payload.append(QByteArrayLiteral("\r\nConnection: close\r\n\r\n"));
    payload.append(response.body);

    socket->write(payload);
    socket->flush();
    socket->disconnectFromHost();
  }

  QTcpServer server_;
};

// Minimal Mattermost /api/v4/websocket stub. It records the authentication_challenge action and
// lets each test send the server frames it wants to exercise.
class WebSocketStub final : public QObject {
 public:
  explicit WebSocketStub(QObject* parent = nullptr)
      : QObject(parent),
        server_(QStringLiteral("mattermost-test-stub"), QWebSocketServer::NonSecureMode, this) {
    if (!server_.listen(QHostAddress::LocalHost, 0)) {
      spdlog::error("FAIL: WebSocket stub cannot listen");
      std::exit(EXIT_FAILURE);
    }
    connect(&server_, &QWebSocketServer::newConnection, this, &WebSocketStub::OnConnection);
  }

  auto Url() const -> QUrl {
    return QUrl(QStringLiteral("ws://127.0.0.1:%1/ws").arg(server_.serverPort()));
  }

  void SendText(const QString& text) {
    for (QWebSocket* socket : std::as_const(sockets_)) {
      socket->sendTextMessage(text);
    }
  }

  bool auth_challenge_received = false;
  QString auth_token;
  QStringList received_messages;

 private:
  void OnConnection() {
    while (QWebSocket* socket = server_.nextPendingConnection()) {
      sockets_.append(socket);
      connect(socket, &QWebSocket::textMessageReceived, this, [this](const QString& text) {
        received_messages.append(text);
        const QJsonDocument document = QJsonDocument::fromJson(text.toUtf8());
        if (!document.isObject()) {
          return;
        }
        const QJsonObject object = document.object();
        if (object.value(QStringLiteral("action")).toString() !=
            QStringLiteral("authentication_challenge")) {
          return;
        }
        auth_challenge_received = true;
        auth_token = object.value(QStringLiteral("data"))
                         .toObject()
                         .value(QStringLiteral("token"))
                         .toString();
      });
      connect(socket, &QWebSocket::disconnected, this, [this, socket]() {
        sockets_.removeAll(socket);
        socket->deleteLater();
      });
    }
  }

  QWebSocketServer server_;
  QList<QWebSocket*> sockets_;
};

void TestWebSocketUrlDerivation() {
  MattermostConfig config;
  config.base_url = QStringLiteral("https://chat.example.com/");
  Require(MattermostClient::BuildWebSocketUrl(config).toString() ==
              QStringLiteral("wss://chat.example.com/api/v4/websocket"),
          "https base should derive a wss URL");

  config.base_url = QStringLiteral("http://127.0.0.1:8065");
  Require(MattermostClient::BuildWebSocketUrl(config).toString() ==
              QStringLiteral("ws://127.0.0.1:8065/api/v4/websocket"),
          "http base should derive a ws URL");

  config.base_url = QStringLiteral("http://127.0.0.1:8065/sub/");
  Require(MattermostClient::BuildWebSocketUrl(config).toString() ==
              QStringLiteral("ws://127.0.0.1:8065/sub/api/v4/websocket"),
          "a base path should be preserved in the websocket URL");

  config.websocket_url = QStringLiteral("wss://ws.example.com/custom");
  Require(MattermostClient::BuildWebSocketUrl(config).toString() ==
              QStringLiteral("wss://ws.example.com/custom"),
          "an explicit websocket_url should win");

  config.websocket_url.clear();
  config.base_url = QStringLiteral("ftp://chat.example.com");
  Require(MattermostClient::BuildWebSocketUrl(config).isEmpty(),
          "an unsupported base scheme should yield an empty websocket URL");
}

void TestRestFetchingAndSending() {
  RestStub rest;
  rest.handler = [](const HttpRequest& request) -> HttpResponse {
    if (request.method == QStringLiteral("GET") &&
        request.path == QStringLiteral("/api/v4/users/me")) {
      return JsonResponse(
          200, QByteArray(R"json({"id":"u1","username":"alice","email":"alice@example.com"})json"));
    }
    if (request.method == QStringLiteral("GET") &&
        request.path == QStringLiteral("/api/v4/users/me/teams")) {
      return JsonResponse(
          200, QByteArray(R"json([{"id":"t1","name":"team1","display_name":"Team One"}])json"));
    }
    if (request.method == QStringLiteral("GET") &&
        request.path == QStringLiteral("/api/v4/users/me/teams/t1/channels")) {
      return JsonResponse(
          200,
          QByteArray(
              R"json([{"id":"c1","name":"town-square","display_name":"Town Square","type":"O","team_id":"t1"}])json"));
    }
    if (request.method == QStringLiteral("GET") &&
        request.path.startsWith(QStringLiteral("/api/v4/channels/c1/posts"))) {
      return JsonResponse(
          200,
          QByteArray(
              R"json({"order":["p2","p1"],"posts":{"p1":{"id":"p1","channel_id":"c1","user_id":"u1","message":"first","create_at":1700000000000},"p2":{"id":"p2","channel_id":"c1","user_id":"u2","message":"second","create_at":1700000001000}}})json"));
    }
    if (request.method == QStringLiteral("POST") &&
        request.path == QStringLiteral("/api/v4/posts")) {
      return JsonResponse(
          201,
          QByteArray(
              R"json({"id":"p3","channel_id":"c1","user_id":"u1","message":"hello there","create_at":1700000002000})json"));
    }
    return JsonResponse(404, QByteArrayLiteral("{}"));
  };

  MattermostClient client;
  MattermostConfig config;
  config.base_url = rest.Url().toString();
  config.token = QStringLiteral("rest-token");
  client.SetConfig(config);

  bool user_done = false;
  bool user_ok = false;
  MattermostUser user;
  QString user_error;
  client.FetchCurrentUser([&](bool ok, const MattermostUser& value, const QString& error) {
    user_done = true;
    user_ok = ok;
    user = value;
    user_error = error;
  });
  Require(WaitUntil([&]() { return user_done; }), "FetchCurrentUser callback timed out");
  Require(user_ok, "FetchCurrentUser should succeed: " + user_error.toStdString());
  Require(user.id == QStringLiteral("u1") && user.username == QStringLiteral("alice") &&
              user.email == QStringLiteral("alice@example.com"),
          "current user fields should parse");
  Require(
      !rest.requests.isEmpty() && rest.requests.last().path == QStringLiteral("/api/v4/users/me"),
      "current user should call /api/v4/users/me");
  Require(rest.requests.last().headers.value(QStringLiteral("authorization")) ==
              QStringLiteral("Bearer rest-token"),
          "REST request should carry the bearer token");

  bool teams_done = false;
  bool teams_ok = false;
  QVector<MattermostTeam> teams;
  QString teams_error;
  client.FetchTeams([&](bool ok, const QVector<MattermostTeam>& value, const QString& error) {
    teams_done = true;
    teams_ok = ok;
    teams = value;
    teams_error = error;
  });
  Require(WaitUntil([&]() { return teams_done; }), "FetchTeams callback timed out");
  Require(teams_ok, "FetchTeams should succeed: " + teams_error.toStdString());
  Require(teams.size() == 1 && teams[0].id == QStringLiteral("t1") &&
              teams[0].name == QStringLiteral("team1") &&
              teams[0].display_name == QStringLiteral("Team One"),
          "team fields should parse");

  bool channels_done = false;
  bool channels_ok = false;
  QVector<MattermostChannel> channels;
  QString channels_error;
  client.FetchChannels(QStringLiteral("t1"),
                       [&](bool ok, const QVector<MattermostChannel>& value, const QString& error) {
                         channels_done = true;
                         channels_ok = ok;
                         channels = value;
                         channels_error = error;
                       });
  Require(WaitUntil([&]() { return channels_done; }), "FetchChannels callback timed out");
  Require(channels_ok, "FetchChannels should succeed: " + channels_error.toStdString());
  Require(channels.size() == 1 && channels[0].id == QStringLiteral("c1") &&
              channels[0].type == QStringLiteral("O") &&
              channels[0].team_id == QStringLiteral("t1"),
          "channel fields should parse");
  Require(rest.requests.last().path == QStringLiteral("/api/v4/users/me/teams/t1/channels"),
          "channels should be requested for the given team");

  bool posts_done = false;
  bool posts_ok = false;
  QVector<MattermostPost> posts;
  QString posts_error;
  client.FetchPosts(QStringLiteral("c1"), 0, 60,
                    [&](bool ok, const QVector<MattermostPost>& value, const QString& error) {
                      posts_done = true;
                      posts_ok = ok;
                      posts = value;
                      posts_error = error;
                    });
  Require(WaitUntil([&]() { return posts_done; }), "FetchPosts callback timed out");
  Require(posts_ok, "FetchPosts should succeed: " + posts_error.toStdString());
  Require(posts.size() == 2 && posts[0].id == QStringLiteral("p2") &&
              posts[0].message == QStringLiteral("second") && posts[1].id == QStringLiteral("p1") &&
              posts[1].message == QStringLiteral("first"),
          "posts should follow the server order and parse");
  const QString posts_path = rest.requests.last().path;
  Require(posts_path.startsWith(QStringLiteral("/api/v4/channels/c1/posts?")),
          "posts should be requested for the given channel");
  Require(posts_path.contains(QStringLiteral("page=0")) &&
              posts_path.contains(QStringLiteral("per_page=60")),
          "posts paging should be passed through");

  bool send_done = false;
  bool send_ok = false;
  MattermostPost sent_post;
  QString send_error;
  client.SendPost(QStringLiteral("c1"), QStringLiteral("hello there"),
                  [&](bool ok, const MattermostPost& value, const QString& error) {
                    send_done = true;
                    send_ok = ok;
                    sent_post = value;
                    send_error = error;
                  });
  Require(WaitUntil([&]() { return send_done; }), "SendPost callback timed out");
  Require(send_ok, "SendPost should succeed: " + send_error.toStdString());
  Require(
      sent_post.id == QStringLiteral("p3") && sent_post.message == QStringLiteral("hello there"),
      "sent post should parse from the response");
  const HttpRequest post_request = rest.requests.last();
  Require(post_request.method == QStringLiteral("POST") &&
              post_request.path == QStringLiteral("/api/v4/posts"),
          "SendPost should POST to /api/v4/posts");
  const QJsonDocument post_body = QJsonDocument::fromJson(post_request.body);
  Require(post_body.isObject() &&
              post_body.object().value(QStringLiteral("channel_id")).toString() ==
                  QStringLiteral("c1") &&
              post_body.object().value(QStringLiteral("message")).toString() ==
                  QStringLiteral("hello there"),
          "SendPost body should carry channel_id and message");
}

void TestRestAuthFailure() {
  RestStub rest;
  rest.handler = [](const HttpRequest&) -> HttpResponse {
    return JsonResponse(
        401,
        QByteArray(
            R"json({"id":"api.context.session_expired.app_error","message":"Invalid or expired session, please login again.","status_code":401})json"));
  };

  MattermostClient client;
  MattermostConfig config;
  config.base_url = rest.Url().toString();
  config.token = QStringLiteral("bad-token");
  client.SetConfig(config);

  bool done = false;
  bool ok = true;
  QString error;
  client.FetchCurrentUser([&](bool success, const MattermostUser&, const QString& err) {
    done = true;
    ok = success;
    error = err;
  });
  Require(WaitUntil([&]() { return done; }), "auth failure callback timed out");
  Require(!ok, "a 401 response should fail the request");
  Require(error.contains(QStringLiteral("Invalid or expired session")),
          "the Mattermost error message should surface: " + error.toStdString());
}

void TestRealtimePostEvents() {
  WebSocketStub websocket;
  MattermostClient client;
  MattermostConfig config;
  config.base_url = QStringLiteral("http://127.0.0.1:1");
  config.websocket_url = websocket.Url().toString();
  config.token = QStringLiteral("ws-token");
  client.SetConfig(config);

  bool state_called = false;
  bool state_connected = false;
  QString state_error;
  client.SetRealtimeStateCallback([&](bool connected, const QString& error) {
    state_called = true;
    state_connected = connected;
    state_error = error;
  });
  QVector<MattermostPost> posts;
  client.SetPostEventCallback([&](const MattermostPost& post) { posts.append(post); });

  client.ConnectRealtime();
  Require(WaitUntil([&]() { return websocket.auth_challenge_received; }),
          "authentication_challenge should arrive at the websocket stub");
  Require(websocket.auth_token == QStringLiteral("ws-token"),
          "authentication_challenge should carry the configured token");

  websocket.SendText(QStringLiteral(R"json({"status":"OK","seq_reply":1})json"));
  Require(WaitUntil([&]() { return state_called; }),
          "the client should report a realtime state after authentication");
  Require(state_connected,
          "authentication OK should report connected: " + state_error.toStdString());
  Require(state_error.isEmpty(), "authentication OK should not carry an error");
  Require(client.IsRealtimeAuthenticated(), "client should be authenticated after auth OK");

  websocket.SendText(QStringLiteral(
      R"json({"event":"posted","data":{"post":"{\"id\":\"p1\",\"channel_id\":\"c1\",\"user_id\":\"u1\",\"message\":\"from webhook\"}"}})json"));
  Require(WaitUntil([&]() { return posts.size() == 1; }),
          "posted event with a stringified post should reach the callback");
  Require(posts[0].id == QStringLiteral("p1") && posts[0].message == QStringLiteral("from webhook"),
          "stringified post payload should parse");

  websocket.SendText(QStringLiteral(
      R"json({"event":"posted","data":{"post":{"id":"p2","channel_id":"c1","user_id":"u2","message":"object form"}}})json"));
  Require(WaitUntil([&]() { return posts.size() == 2; }),
          "posted event with an object post should reach the callback");
  Require(posts[1].id == QStringLiteral("p2") && posts[1].message == QStringLiteral("object form"),
          "object post payload should parse");

  client.DisconnectRealtime();
  Require(WaitUntil([&]() { return !client.IsRealtimeAuthenticated(); }),
          "disconnect should clear the authenticated state");
}

void TestInvalidConfig() {
  MattermostClient client;

  bool fetch_done = false;
  bool fetch_ok = true;
  QString fetch_error;
  client.FetchCurrentUser([&](bool ok, const MattermostUser&, const QString& error) {
    fetch_done = true;
    fetch_ok = ok;
    fetch_error = error;
  });
  Require(WaitUntil([&]() { return fetch_done; }), "invalid config fetch callback timed out");
  Require(!fetch_ok && fetch_error.contains(QStringLiteral("token")),
          "a missing token should fail REST requests");

  bool state_done = false;
  bool state_connected = true;
  QString state_error;
  client.SetRealtimeStateCallback([&](bool connected, const QString& error) {
    state_done = true;
    state_connected = connected;
    state_error = error;
  });
  client.ConnectRealtime();
  Require(WaitUntil([&]() { return state_done; }), "invalid config realtime callback timed out");
  Require(!state_connected && state_error.contains(QStringLiteral("token")),
          "a missing token should fail the realtime connection");
}

}  // namespace

int main(int argc, char** argv) {
  QCoreApplication application(argc, argv);
  (void)application;

  TestWebSocketUrlDerivation();
  TestRestFetchingAndSending();
  TestRestAuthFailure();
  TestRealtimePostEvents();
  TestInvalidConfig();

  spdlog::info("All Mattermost client tests passed.");
  return EXIT_SUCCESS;
}
