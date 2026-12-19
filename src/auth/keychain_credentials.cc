#include "auth/keychain_credentials.h"

#include <qtkeychain/keychain.h>

#include <QEventLoop>
#include <QString>
#include <QTimer>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace cppwiki::auth {
namespace {

constexpr int kKeychainTimeoutMs = 5000;

auto RunJob(QKeychain::Job* job) -> void {
  QEventLoop loop;
  QTimer timeout;
  timeout.setSingleShot(true);
  QObject::connect(job, &QKeychain::Job::finished, &loop, &QEventLoop::quit);
  QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
  job->start();
  timeout.start(kKeychainTimeoutMs);
  loop.exec();
}

}  // namespace

KeychainCredentials::KeychainCredentials(QString service_name)
    : service_name_(std::move(service_name)) {}

auto KeychainCredentials::StorageKey(std::string_view credential_id) const -> QString {
  return QStringLiteral("credential:") +
         QString::fromUtf8(credential_id.data(), static_cast<qsizetype>(credential_id.size()));
}

auto KeychainCredentials::Acquire(std::string_view credential_id) -> std::optional<std::string> {
  auto job = std::make_unique<QKeychain::ReadPasswordJob>(service_name_);
  job->setKey(StorageKey(credential_id));
  RunJob(job.get());
  if (job->error() != QKeychain::NoError) {
    return std::nullopt;
  }
  return job->textData().toStdString();
}

auto KeychainCredentials::Save(std::string_view credential_id, std::string_view secret) -> bool {
  auto job = std::make_unique<QKeychain::WritePasswordJob>(service_name_);
  job->setKey(StorageKey(credential_id));
  job->setTextData(QString::fromUtf8(secret.data(), static_cast<qsizetype>(secret.size())));
  RunJob(job.get());
  return job->error() == QKeychain::NoError;
}

auto KeychainCredentials::Clear(std::string_view credential_id) -> bool {
  auto job = std::make_unique<QKeychain::DeletePasswordJob>(service_name_);
  job->setKey(StorageKey(credential_id));
  RunJob(job.get());
  return job->error() == QKeychain::NoError || job->error() == QKeychain::EntryNotFound;
}

}  // namespace cppwiki::auth
