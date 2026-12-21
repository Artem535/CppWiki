#include "mail/mail_outbox.h"

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QString>
#include <QUuid>
#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cppwiki::mail {
namespace {

auto QStr(std::string_view value) -> QString {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

auto Now() -> std::string {
  return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString();
}

auto ReadString(const QJsonObject& object, const QString& key) -> std::string {
  return object.value(key).toString().toStdString();
}

auto WriteInvitation(const MailInvitation& invitation) -> QJsonObject {
  QJsonArray recipients;
  for (const auto& recipient : invitation.recipients) {
    recipients.append(QJsonObject{
        {QStringLiteral("email"), QStr(recipient.email)},
        {QStringLiteral("name"), QStr(recipient.name)},
    });
  }
  return QJsonObject{
      {QStringLiteral("event_id"), QStr(invitation.event_id)},
      {QStringLiteral("event_title"), QStr(invitation.event_title)},
      {QStringLiteral("subject"), QStr(invitation.subject)},
      {QStringLiteral("body"), QStr(invitation.body)},
      {QStringLiteral("ics"), QStr(invitation.ics)},
      {QStringLiteral("organizer_email"), QStr(invitation.organizer_email)},
      {QStringLiteral("organizer_name"), QStr(invitation.organizer_name)},
      {QStringLiteral("recipients"), recipients},
  };
}

auto ReadInvitation(const QJsonObject& object) -> MailInvitation {
  MailInvitation invitation;
  invitation.event_id = ReadString(object, QStringLiteral("event_id"));
  invitation.event_title = ReadString(object, QStringLiteral("event_title"));
  invitation.subject = ReadString(object, QStringLiteral("subject"));
  invitation.body = ReadString(object, QStringLiteral("body"));
  invitation.ics = ReadString(object, QStringLiteral("ics"));
  invitation.organizer_email = ReadString(object, QStringLiteral("organizer_email"));
  invitation.organizer_name = ReadString(object, QStringLiteral("organizer_name"));
  for (const auto& value : object.value(QStringLiteral("recipients")).toArray()) {
    const auto recipient = value.toObject();
    invitation.recipients.push_back(MailRecipient{
        .email = ReadString(recipient, QStringLiteral("email")),
        .name = ReadString(recipient, QStringLiteral("name")),
    });
  }
  return invitation;
}

auto WriteEntry(const MailOutboxEntry& entry) -> QJsonObject {
  return QJsonObject{
      {QStringLiteral("id"), QStr(entry.id)},
      {QStringLiteral("invitation"), WriteInvitation(entry.invitation)},
      {QStringLiteral("status"), QStr(entry.status)},
      {QStringLiteral("error"), QStr(entry.error)},
      {QStringLiteral("created_at"), QStr(entry.created_at)},
      {QStringLiteral("updated_at"), QStr(entry.updated_at)},
  };
}

auto ReadEntry(const QJsonObject& object) -> MailOutboxEntry {
  MailOutboxEntry entry;
  entry.id = ReadString(object, QStringLiteral("id"));
  entry.invitation = ReadInvitation(object.value(QStringLiteral("invitation")).toObject());
  entry.status = ReadString(object, QStringLiteral("status"));
  entry.error = ReadString(object, QStringLiteral("error"));
  entry.created_at = ReadString(object, QStringLiteral("created_at"));
  entry.updated_at = ReadString(object, QStringLiteral("updated_at"));
  return entry;
}

auto ReadEntries(const std::filesystem::path& path, std::vector<MailOutboxEntry>* entries,
                 std::string* error) -> bool {
  if (path.empty()) {
    if (error != nullptr) {
      *error = "Mail plugin storage is not available.";
    }
    return false;
  }
  if (!std::filesystem::exists(path)) {
    entries->clear();
    return true;
  }
  QFile file(QString::fromStdString(path.string()));
  if (!file.open(QIODevice::ReadOnly)) {
    if (error != nullptr) {
      *error = "Could not read the mail outbox.";
    }
    return false;
  }
  const auto document = QJsonDocument::fromJson(file.readAll());
  if (!document.isObject() ||
      document.object().value(QStringLiteral("schema_version")).toInt() != 1) {
    if (error != nullptr) {
      *error = "The mail outbox is invalid.";
    }
    return false;
  }
  entries->clear();
  for (const auto& value : document.object().value(QStringLiteral("invitations")).toArray()) {
    if (!value.isObject()) {
      if (error != nullptr) {
        *error = "The mail outbox contains an invalid invitation.";
      }
      return false;
    }
    auto entry = ReadEntry(value.toObject());
    if (entry.id.empty()) {
      if (error != nullptr) {
        *error = "The mail outbox contains an invitation without an id.";
      }
      return false;
    }
    entries->push_back(std::move(entry));
  }
  return true;
}

auto WriteEntries(const std::filesystem::path& path, const std::vector<MailOutboxEntry>& entries,
                  std::string* error) -> bool {
  std::error_code filesystem_error;
  std::filesystem::create_directories(path.parent_path(), filesystem_error);
  QSaveFile file(QString::fromStdString(path.string()));
  if (!file.open(QIODevice::WriteOnly)) {
    if (error != nullptr) {
      *error = "Could not write the mail outbox.";
    }
    return false;
  }
  QJsonArray invitations;
  for (const auto& entry : entries) {
    invitations.append(WriteEntry(entry));
  }
  const QJsonObject root{
      {QStringLiteral("schema_version"), 1},
      {QStringLiteral("invitations"), invitations},
  };
  file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
  if (!file.commit()) {
    if (error != nullptr) {
      *error = "Could not save the mail outbox.";
    }
    return false;
  }
  return true;
}

}  // namespace

MailOutbox::MailOutbox(std::filesystem::path path) : path_(std::move(path)) {}

auto MailOutbox::Path() const -> const std::filesystem::path& {
  return path_;
}

auto MailOutbox::Load(std::string* error) const -> std::vector<MailOutboxEntry> {
  if (error != nullptr) {
    error->clear();
  }
  std::vector<MailOutboxEntry> entries;
  if (!ReadEntries(path_, &entries, error)) {
    return {};
  }
  return entries;
}

auto MailOutbox::Queue(const MailInvitation& invitation, std::string* error)
    -> std::optional<std::string> {
  if (error != nullptr) {
    error->clear();
  }
  auto entries = Load(error);
  if (error != nullptr && !error->empty()) {
    return std::nullopt;
  }
  const auto now = Now();
  MailOutboxEntry entry;
  entry.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
  entry.invitation = invitation;
  entry.status = "queued";
  entry.created_at = now;
  entry.updated_at = now;
  entries.push_back(entry);
  if (!WriteEntries(path_, entries, error)) {
    return std::nullopt;
  }
  return entry.id;
}

auto MailOutbox::Remove(std::string_view id, std::string* error) -> bool {
  if (error != nullptr) {
    error->clear();
  }
  auto entries = Load(error);
  if (error != nullptr && !error->empty()) {
    return false;
  }
  const auto found = std::find_if(entries.begin(), entries.end(),
                                  [id](const auto& entry) { return entry.id == id; });
  if (found == entries.end()) {
    if (error != nullptr) {
      *error = "The invitation was not found in the outbox.";
    }
    return false;
  }
  entries.erase(found);
  return WriteEntries(path_, entries, error);
}

auto MailOutbox::UpdateStatus(std::string_view id, std::string_view status,
                              std::string_view error_text, std::string* out_error) -> bool {
  if (out_error != nullptr) {
    out_error->clear();
  }
  auto entries = Load(out_error);
  if (out_error != nullptr && !out_error->empty()) {
    return false;
  }
  const auto found = std::find_if(entries.begin(), entries.end(),
                                  [id](const auto& entry) { return entry.id == id; });
  if (found == entries.end()) {
    if (out_error != nullptr) {
      *out_error = "The invitation was not found in the outbox.";
    }
    return false;
  }
  found->status = std::string(status);
  found->error = std::string(error_text);
  found->updated_at = Now();
  return WriteEntries(path_, entries, out_error);
}

}  // namespace cppwiki::mail
