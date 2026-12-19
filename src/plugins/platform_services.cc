#include "plugins/platform_services.h"

#include <spdlog/spdlog.h>

#include <QEventLoop>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSettings>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <chrono>
#include <string>
#include <string_view>

namespace cppwiki::plugins {
namespace {

auto QSettingsKey(std::string_view key) -> QString {
  return QString::fromUtf8(key.data(), static_cast<qsizetype>(key.size()));
}

constexpr int kRequestTimeoutMs = 30000;

}  // namespace

auto QSettingsPluginSettings::Get(std::string_view key) -> std::optional<std::string> {
  QSettings settings;
  const auto value = settings.value(QSettingsKey(key));
  if (!value.isValid()) {
    return std::nullopt;
  }
  return value.toString().toStdString();
}

auto QSettingsPluginSettings::Set(std::string_view key, std::string_view value) -> bool {
  QSettings settings;
  settings.setValue(QSettingsKey(key),
                    QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size())));
  return settings.status() == QSettings::NoError;
}

auto QtNetworkBroker::Request(const NetworkRequest& request) -> NetworkResponse {
  QNetworkAccessManager manager;
  QNetworkRequest network_request(QUrl(QString::fromStdString(request.url)));
  network_request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                               QNetworkRequest::NoLessSafeRedirectPolicy);
  for (const auto& [name, value] : request.headers) {
    network_request.setRawHeader(QByteArray::fromStdString(name), QByteArray::fromStdString(value));
  }

  const auto method = QString::fromStdString(request.method).toUpper();
  const auto body = QByteArray::fromStdString(request.body);
  QNetworkReply* reply = nullptr;
  if (method == QStringLiteral("GET")) {
    reply = manager.get(network_request);
  } else if (method == QStringLiteral("POST")) {
    reply = manager.post(network_request, body);
  } else if (method == QStringLiteral("PUT")) {
    reply = manager.put(network_request, body);
  } else if (method == QStringLiteral("DELETE")) {
    reply = manager.deleteResource(network_request);
  } else {
    reply = manager.sendCustomRequest(network_request, method.toUtf8(), body);
  }

  QEventLoop loop;
  QTimer timeout;
  timeout.setSingleShot(true);
  bool timed_out = false;
  QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
  QObject::connect(&timeout, &QTimer::timeout, &loop, [&] {
    timed_out = true;
    reply->abort();
    loop.quit();
  });
  timeout.start(kRequestTimeoutMs);
  loop.exec();

  NetworkResponse response;
  response.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  response.body = reply->readAll().toStdString();
  if (timed_out) {
    response.error = "request timeout";
  } else if (reply->error() != QNetworkReply::NoError) {
    response.error = reply->errorString().toStdString();
  }
  reply->deleteLater();
  return response;
}

void SpdlogPluginLog::Write(LogLevel level, std::string_view message) {
  const std::string text(message.data(), message.size());
  switch (level) {
    case LogLevel::kDebug:
      spdlog::debug("{}", text);
      break;
    case LogLevel::kInfo:
      spdlog::info("{}", text);
      break;
    case LogLevel::kWarn:
      spdlog::warn("{}", text);
      break;
    case LogLevel::kError:
      spdlog::error("{}", text);
      break;
  }
}

}  // namespace cppwiki::plugins
