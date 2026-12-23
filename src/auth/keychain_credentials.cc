#include "auth/keychain_credentials.h"

#include <qtkeychain/keychain.h>

#include <QEventLoop>
#include <QString>
#include <optional>
#include <string>
#include <string_view>

namespace cppwiki::auth {

KeychainCredentials::KeychainCredentials(QString service_name)
    : service_name_(std::move(service_name)) {}

auto KeychainCredentials::StorageKey(std::string_view credential_id) const -> QString {
  return QStringLiteral("credential:") +
         QString::fromUtf8(credential_id.data(), static_cast<qsizetype>(credential_id.size()));
}

auto KeychainCredentials::Acquire(std::string_view credential_id) -> std::optional<std::string> {
  auto* job = new QKeychain::ReadPasswordJob(service_name_);
  job->setKey(StorageKey(credential_id));
  // QKeychain jobs own and delete themselves after finished(). Read the result inside the
  // finished callback, while the job is still alive, rather than touching the job pointer after
  // the wait loop returns. A queued QKeychain JobExecutor callback may still be pending at that
  // point; retaining no pointer avoids racing its destruction.
  std::optional<std::string> result;
  QEventLoop loop;
  QObject::connect(job, &QKeychain::Job::finished, &loop, [&] {
    if (job->error() == QKeychain::NoError) {
      result = job->textData().toStdString();
    }
    loop.quit();
  });
  job->start();
  loop.exec();
  return result;
}

auto KeychainCredentials::Save(std::string_view credential_id, std::string_view secret) -> bool {
  auto* job = new QKeychain::WritePasswordJob(service_name_);
  job->setKey(StorageKey(credential_id));
  job->setTextData(QString::fromUtf8(secret.data(), static_cast<qsizetype>(secret.size())));
  bool success = false;
  QEventLoop loop;
  QObject::connect(job, &QKeychain::Job::finished, &loop, [&] {
    success = job->error() == QKeychain::NoError;
    loop.quit();
  });
  job->start();
  loop.exec();
  return success;
}

auto KeychainCredentials::Clear(std::string_view credential_id) -> bool {
  auto* job = new QKeychain::DeletePasswordJob(service_name_);
  job->setKey(StorageKey(credential_id));
  bool success = false;
  QEventLoop loop;
  QObject::connect(job, &QKeychain::Job::finished, &loop, [&] {
    success = job->error() == QKeychain::NoError || job->error() == QKeychain::EntryNotFound;
    loop.quit();
  });
  job->start();
  loop.exec();
  return success;
}

}  // namespace cppwiki::auth
