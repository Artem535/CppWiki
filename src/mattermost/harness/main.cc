#include <QCoreApplication>
#include <QEventLoop>
#include <QString>
#include <QTimer>
#include <QVector>
#include <atomic>
#include <csignal>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "mattermost/mattermost_client.h"

namespace {

using namespace cppwiki::mattermost;

std::atomic<bool> g_interrupted{false};

void OnSignal(int) {
  g_interrupted.store(true);
}

void PrintUsage() {
  std::cout << "Usage:\n"
            << "  cppwiki-chat --url URL --token TOKEN [--team ID] [--channel ID]\n"
            << "                [--message TEXT] [--watch]\n"
            << "\n"
            << "  Without --channel, lists teams and their channels.\n"
            << "  With --channel, prints recent posts and optionally sends --message.\n"
            << "  With --watch, prints new posts from the websocket until Ctrl+C.\n";
}

auto FlagValue(int argc, char** argv, int& index) -> std::string {
  if (index + 1 >= argc) {
    return {};
  }
  return argv[++index];
}

template <typename T, typename Start>
auto RunAsync(Start start, T* out, QString* error) -> bool {
  struct State {
    bool done = false;
    bool ok = false;
    T value{};
    QString error;
  };
  auto state = std::make_shared<State>();
  auto loop = std::make_shared<QEventLoop>();
  QTimer timer;
  timer.setSingleShot(true);
  QObject::connect(&timer, &QTimer::timeout, loop.get(), &QEventLoop::quit);
  timer.start(20000);

  start([state, loop](bool success, const T& value, const QString& callback_error) {
    state->done = true;
    state->ok = success;
    state->value = value;
    state->error = callback_error;
    loop->quit();
  });
  loop->exec();

  if (!state->done) {
    *error = QStringLiteral("request timed out");
    return false;
  }
  *error = state->error;
  if (state->ok) {
    *out = state->value;
  }
  return state->ok;
}

void PrintPost(const MattermostPost& post) {
  std::cout << post.channel_id.toStdString() << "  " << post.id.toStdString() << "  "
            << post.user_id.toStdString() << ": " << post.message.toStdString() << std::endl;
}

}  // namespace

int main(int argc, char** argv) {
  QCoreApplication application(argc, argv);
  std::signal(SIGINT, OnSignal);
  std::signal(SIGTERM, OnSignal);

  if (argc <= 1) {
    PrintUsage();
    return EXIT_SUCCESS;
  }

  std::string url;
  std::string opaque_value;
  std::string team_id;
  std::string channel_id;
  std::string message;
  bool watch = false;

  for (int index = 1; index < argc; ++index) {
    const std::string argument = argv[index];
    if (argument == "--url") {
      url = FlagValue(argc, argv, index);
    } else if (argument == "--token") {
      opaque_value = FlagValue(argc, argv, index);
    } else if (argument == "--team") {
      team_id = FlagValue(argc, argv, index);
    } else if (argument == "--channel") {
      channel_id = FlagValue(argc, argv, index);
    } else if (argument == "--message") {
      message = FlagValue(argc, argv, index);
    } else if (argument == "--watch") {
      watch = true;
    } else {
      std::cerr << "Unknown argument: " << argument << "\n";
      PrintUsage();
      return EXIT_FAILURE;
    }
  }

  if (url.empty() || opaque_value.empty()) {
    std::cerr << "--url and --token are required\n";
    PrintUsage();
    return EXIT_FAILURE;
  }
  if (!message.empty() && channel_id.empty()) {
    std::cerr << "--message requires --channel\n";
    return EXIT_FAILURE;
  }

  MattermostClient client;
  MattermostConfig config;
  config.base_url = QString::fromStdString(url);
  config.token = QString::fromStdString(opaque_value);
  client.SetConfig(config);

  MattermostUser user;
  QString error;
  const auto fetch_user = [&](auto callback) { client.FetchCurrentUser(std::move(callback)); };
  if (!RunAsync(fetch_user, &user, &error)) {
    std::cerr << "Fetch current user failed: " << error.toStdString() << "\n";
    return EXIT_FAILURE;
  }
  std::cout << "Authenticated as " << user.username.toStdString() << " (" << user.id.toStdString()
            << ")" << std::endl;

  if (channel_id.empty()) {
    QVector<MattermostTeam> teams;
    QString teams_error;
    const auto fetch_teams = [&](auto callback) { client.FetchTeams(std::move(callback)); };
    if (!RunAsync(fetch_teams, &teams, &teams_error)) {
      std::cerr << "Fetch teams failed: " << teams_error.toStdString() << "\n";
      return EXIT_FAILURE;
    }
    for (const auto& team : teams) {
      if (!team_id.empty() && team.id != QString::fromStdString(team_id)) {
        continue;
      }
      std::cout << "Team " << team.id.toStdString() << "  " << team.name.toStdString() << "  "
                << team.display_name.toStdString() << std::endl;
      QVector<MattermostChannel> channels;
      QString channels_error;
      const auto fetch_channels = [&](auto callback) {
        client.FetchChannels(team.id, std::move(callback));
      };
      if (!RunAsync(fetch_channels, &channels, &channels_error)) {
        std::cerr << "Fetch channels failed for team " << team.id.toStdString() << ": "
                  << channels_error.toStdString() << "\n";
        continue;
      }
      for (const auto& channel : channels) {
        std::cout << "  " << channel.id.toStdString() << "  " << channel.name.toStdString() << "  "
                  << channel.display_name.toStdString() << "  [" << channel.type.toStdString()
                  << "]" << std::endl;
      }
    }
  } else {
    const QString channel = QString::fromStdString(channel_id);
    QVector<MattermostPost> posts;
    QString posts_error;
    const auto fetch_posts = [&](auto callback) {
      client.FetchPosts(channel, 0, 60, std::move(callback));
    };
    if (!RunAsync(fetch_posts, &posts, &posts_error)) {
      std::cerr << "Fetch posts failed: " << posts_error.toStdString() << "\n";
      return EXIT_FAILURE;
    }
    for (const auto& post : posts) {
      PrintPost(post);
    }
    if (!message.empty()) {
      MattermostPost sent;
      QString send_error;
      const auto send_post = [&](auto callback) {
        client.SendPost(channel, QString::fromStdString(message), std::move(callback));
      };
      if (!RunAsync(send_post, &sent, &send_error)) {
        std::cerr << "Send post failed: " << send_error.toStdString() << "\n";
        return EXIT_FAILURE;
      }
      std::cout << "Sent post " << sent.id.toStdString() << std::endl;
    }
  }

  if (!watch) {
    return EXIT_SUCCESS;
  }

  const QString watch_channel = QString::fromStdString(channel_id);
  client.SetRealtimeStateCallback([](bool connected, const QString& realtime_error) {
    if (connected) {
      std::cout << "Realtime connected" << std::endl;
    } else if (!realtime_error.isEmpty()) {
      std::cerr << "Realtime error: " << realtime_error.toStdString() << std::endl;
    }
  });
  client.SetPostEventCallback([watch_channel](const MattermostPost& post) {
    if (!watch_channel.isEmpty() && post.channel_id != watch_channel) {
      return;
    }
    PrintPost(post);
  });
  client.ConnectRealtime();

  QTimer poll;
  QObject::connect(&poll, &QTimer::timeout, []() {
    if (g_interrupted.load()) {
      QCoreApplication::quit();
    }
  });
  poll.start(100);
  QCoreApplication::exec();
  client.DisconnectRealtime();
  return EXIT_SUCCESS;
}
