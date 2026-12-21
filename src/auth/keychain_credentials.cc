#include "auth/keychain_credentials.h"

#include <qtkeychain/keychain.h>

#include <QEventLoop>
#include <QString>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace cppwiki::auth {
namespace {

auto RunJob(QKeychain::Job* job) -> void {
  // QKeychain jobs auto-delete themselves by default. The caller owns the job through a
  // unique_ptr and reads its result after the wait loop, so let that unique_ptr manage the
  // lifetime; otherwise a fast keychain reply can be deleted before Acquire/Save reads it.
  job->setAutoDelete(false);
  QEventLoop loop;
  QObject::connect(job, &QKeychain::Job::finished, &loop, &QEventLoop::quit);
  job->start();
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
