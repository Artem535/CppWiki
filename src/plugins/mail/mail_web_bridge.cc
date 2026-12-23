#include "plugins/mail/mail_web_bridge.h"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QFile>
#include <QFileDialog>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QPointer>
#include <QRunnable>
#include <QString>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <algorithm>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "calendar/calendar_service.h"
#include "document/calendar_entities_schema.h"
#include "mail/ews_calendar_sync.h"
#include "mail/ews_mailbox.h"
#include "mail/ews_transport.h"
#include "mail/mail_invitation.h"
#include "mail/mail_outbox.h"

namespace cppwiki::plugins::mail {
namespace {

auto QStr(std::string_view value) -> QString {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

auto JsonOf(const QJsonObject& object) -> QString {
  return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

auto OkObject() -> QJsonObject {
  return QJsonObject{{QStringLiteral("ok"), true}};
}

auto ErrorObject(const std::string& error) -> QJsonObject {
  return QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStr(error)}};
}

class MailOperation final : public QRunnable {
 public:
  using Task = std::function<QString()>;

  MailOperation(QPointer<MailWebBridge> bridge, QString request_id, Task task)
      : bridge_(std::move(bridge)), request_id_(std::move(request_id)), task_(std::move(task)) {}

  void run() override {
    QString result;
    try {
      result = task_();
    } catch (const std::exception& exception) {
      result = JsonOf(ErrorObject(exception.what()));
    } catch (...) {
      result = JsonOf(ErrorObject("The EWS operation failed."));
    }
    if (!bridge_) {
      return;
    }
    QMetaObject::invokeMethod(
        bridge_.data(),
        [bridge = bridge_, request_id = request_id_, result = std::move(result)]() {
          if (bridge) {
            emit bridge->operationFinished(request_id, result);
          }
        },
        Qt::QueuedConnection);
  }

 private:
  QPointer<MailWebBridge> bridge_;
  QString request_id_;
  Task task_;
};

struct MailDocuments {
  std::vector<cppwiki::calendar::CalendarEventEntry> events;
  std::vector<cppwiki::calendar::ClientProfileEntry> clients;
  std::vector<cppwiki::calendar::ColleagueProfileEntry> colleagues;
  std::vector<cppwiki::calendar::ColleagueGroupEntry> groups;
  std::string error;
};

auto LoadDocuments(IDocumentAccess& documents) -> MailDocuments {
  MailDocuments result;
  for (const auto& entry : documents.ListDocuments()) {
    const auto body = documents.Read(entry.kind, entry.id);
    if (!body) {
      continue;
    }
    const auto view = std::string_view(*body);
    std::string error;
    if (entry.kind == document::DocumentKind::kCalendarEvent.key()) {
      cppwiki::calendar::CalendarEventEntry event;
      event.id = entry.id;
      event.content_version = entry.content_version;
      if (document::ParseCalendarEventDocument(view, &event.document, &error)) {
        result.events.push_back(std::move(event));
      } else if (result.error.empty()) {
        result.error = error;
      }
    } else if (entry.kind == document::DocumentKind::kClientProfile.key()) {
      cppwiki::calendar::ClientProfileEntry client;
      client.id = entry.id;
      client.content_version = entry.content_version;
      if (document::ParseClientProfileDocument(view, &client.document, &error)) {
        result.clients.push_back(std::move(client));
      }
    } else if (entry.kind == document::DocumentKind::kColleagueProfile.key()) {
      cppwiki::calendar::ColleagueProfileEntry colleague;
      colleague.id = entry.id;
      colleague.content_version = entry.content_version;
      if (document::ParseColleagueProfileDocument(view, &colleague.document, &error)) {
        result.colleagues.push_back(std::move(colleague));
      }
    } else if (entry.kind == document::DocumentKind::kColleagueGroup.key()) {
      cppwiki::calendar::ColleagueGroupEntry group;
      group.id = entry.id;
      group.content_version = entry.content_version;
      if (document::ParseColleagueGroupDocument(view, &group.document, &error)) {
        result.groups.push_back(std::move(group));
      }
    }
  }
  std::sort(result.events.begin(), result.events.end(), [](const auto& left, const auto& right) {
    return left.document.start < right.document.start;
  });
  return result;
}

auto FindEvent(const MailDocuments& documents, std::string_view id)
    -> const cppwiki::calendar::CalendarEventEntry* {
  const auto found = std::find_if(documents.events.begin(), documents.events.end(),
                                  [id](const auto& entry) { return entry.id == id; });
  return found == documents.events.end() ? nullptr : &*found;
}

auto InvitationToJson(const cppwiki::mail::MailInvitation& invitation) -> QJsonObject {
  QJsonArray recipients;
  for (const auto& recipient : invitation.recipients) {
    recipients.append(QJsonObject{
        {QStringLiteral("name"), QStr(recipient.name)},
        {QStringLiteral("email"), QStr(recipient.email)},
    });
  }
  return QJsonObject{
      {QStringLiteral("eventId"), QStr(invitation.event_id)},
      {QStringLiteral("eventTitle"), QStr(invitation.event_title)},
      {QStringLiteral("subject"), QStr(invitation.subject)},
      {QStringLiteral("body"), QStr(invitation.body)},
      {QStringLiteral("ics"), QStr(invitation.ics)},
      {QStringLiteral("recipients"), recipients},
      {QStringLiteral("organizerName"), QStr(invitation.organizer_name)},
      {QStringLiteral("organizerEmail"), QStr(invitation.organizer_email)},
  };
}

auto RecipientToJson(const cppwiki::mail::EwsMailRecipient& recipient) -> QJsonObject {
  return QJsonObject{
      {QStringLiteral("name"), QStr(recipient.name)},
      {QStringLiteral("email"), QStr(recipient.email)},
  };
}

auto RecipientsToJson(const std::vector<cppwiki::mail::EwsMailRecipient>& recipients)
    -> QJsonArray {
  QJsonArray result;
  for (const auto& recipient : recipients) {
    result.append(RecipientToJson(recipient));
  }
  return result;
}

auto MailSummaryToJson(const cppwiki::mail::EwsMailSummary& summary) -> QJsonObject {
  return QJsonObject{
      {QStringLiteral("id"), QStr(summary.id)},
      {QStringLiteral("subject"), QStr(summary.subject)},
      {QStringLiteral("senderName"), QStr(summary.sender_name)},
      {QStringLiteral("senderEmail"), QStr(summary.sender_email)},
      {QStringLiteral("displayTo"), QStr(summary.display_to)},
      {QStringLiteral("to"), RecipientsToJson(summary.to)},
      {QStringLiteral("dateReceived"), QStr(summary.date_received)},
      {QStringLiteral("isRead"), summary.is_read},
      {QStringLiteral("hasAttachments"), summary.has_attachments},
  };
}

auto MailAttachmentToJson(const cppwiki::mail::EwsMailAttachment& attachment) -> QJsonObject {
  return QJsonObject{
      {QStringLiteral("id"), QStr(attachment.id)},
      {QStringLiteral("name"), QStr(attachment.name)},
      {QStringLiteral("contentType"), QStr(attachment.content_type)},
      {QStringLiteral("size"), static_cast<qint64>(attachment.size)},
      {QStringLiteral("inline"), attachment.inline_attachment},
  };
}

auto MailListToJson(const cppwiki::mail::EwsMailList& list, cppwiki::mail::EwsMailFolder folder)
    -> QJsonObject {
  QJsonArray messages;
  for (const auto& message : list.messages) {
    messages.append(MailSummaryToJson(message));
  }
  auto root = OkObject();
  root.insert(QStringLiteral("folder"), QStr(cppwiki::mail::EwsMailFolderKey(folder)));
  root.insert(QStringLiteral("offset"), static_cast<qint64>(list.offset));
  root.insert(QStringLiteral("hasMore"), list.has_more);
  root.insert(QStringLiteral("messages"), messages);
  return root;
}

auto MailDetailToJson(const cppwiki::mail::EwsMailDetail& detail) -> QJsonObject {
  auto root = OkObject();
  root.insert(QStringLiteral("message"), MailSummaryToJson(detail.summary));
  root.insert(QStringLiteral("cc"), RecipientsToJson(detail.cc));
  root.insert(QStringLiteral("bcc"), RecipientsToJson(detail.bcc));
  root.insert(QStringLiteral("body"), QStr(detail.body));
  root.insert(QStringLiteral("bodyType"), QStr(detail.body_type));
  QJsonArray attachments;
  for (const auto& attachment : detail.attachments) {
    attachments.append(MailAttachmentToJson(attachment));
  }
  root.insert(QStringLiteral("attachments"), attachments);
  return root;
}

auto TrimmedRecipientToken(QString token) -> QString {
  token = token.trimmed();
  if (token.size() >= 2 && token.startsWith('"') && token.endsWith('"')) {
    token = token.mid(1, token.size() - 2);
  }
  return token;
}

auto ParseRecipients(const QString& input, std::vector<cppwiki::mail::EwsMailRecipient>* out,
                     std::string* error) -> bool {
  out->clear();
  const auto text = input.trimmed();
  if (text.isEmpty()) {
    return true;
  }
  QStringList tokens;
  QString current;
  int angle_depth = 0;
  bool quoted = false;
  for (const QChar character : text) {
    if (character == '"') {
      quoted = !quoted;
    } else if (!quoted) {
      if (character == '<') {
        ++angle_depth;
      } else if (character == '>' && angle_depth > 0) {
        --angle_depth;
      } else if ((character == ',' || character == ';') && angle_depth == 0) {
        tokens.push_back(current);
        current.clear();
        continue;
      }
    }
    current.append(character);
  }
  tokens.push_back(current);

  for (const auto& raw_token : tokens) {
    const auto token = raw_token.trimmed();
    if (token.isEmpty()) {
      continue;
    }
    cppwiki::mail::EwsMailRecipient recipient;
    const auto left = token.lastIndexOf('<');
    const auto right = token.lastIndexOf('>');
    if (left >= 0 && right > left) {
      recipient.name = TrimmedRecipientToken(token.left(left)).toStdString();
      recipient.email = token.mid(left + 1, right - left - 1).trimmed().toStdString();
    } else {
      recipient.email = token.toStdString();
    }
    if (recipient.email.empty() || recipient.email.find('@') == std::string::npos) {
      if (error != nullptr) {
        *error = "Invalid email address: " + token.toStdString();
      }
      return false;
    }
    out->push_back(std::move(recipient));
  }
  return true;
}

auto OutboxPath(IPluginStorage& storage) -> std::filesystem::path {
  const auto root = storage.Root();
  return root.empty() ? std::filesystem::path() : root / "outbox.json";
}

auto MakeEwsConfig(IPluginSettings& settings, ICredentials& credentials,
                   const std::vector<std::string>& allowed_hosts) -> cppwiki::mail::EwsConfig {
  cppwiki::mail::EwsConfig config;
  config.url = settings.Get("ews_url").value_or(std::string());
  config.domain = settings.Get("ews_domain").value_or(std::string());
  config.username = settings.Get("ews_username").value_or(std::string());
  config.auth = settings.Get("ews_auth").value_or(std::string("ntlm"));
  config.password = credentials.Acquire("ews-password").value_or(std::string());
  config.allowed_hosts = allowed_hosts;
  return config;
}

auto BuildInvitation(IPluginSettings& settings, const MailDocuments& documents,
                     std::string_view event_id, cppwiki::mail::MailInvitation* invitation,
                     std::string* error) -> bool {
  const auto* event = FindEvent(documents, event_id);
  if (event == nullptr) {
    if (error != nullptr) {
      *error = "The selected calendar event is no longer available.";
    }
    return false;
  }
  const auto organizer_name = settings.Get("organizer_name").value_or(std::string());
  const auto organizer_email = settings.Get("organizer_email").value_or(std::string());
  const auto built = cppwiki::mail::BuildMailInvitation(
      event->document, event->id, documents.clients, documents.colleagues, documents.groups,
      organizer_name, organizer_email, event->content_version, error);
  if (!built) {
    return false;
  }
  *invitation = *built;
  return true;
}

}  // namespace

MailWebBridge::MailWebBridge(IDocumentAccess& documents, IPluginSettings& settings,
                             IPluginStorage& storage, ICredentials& credentials,
                             std::vector<std::string> ews_allowed_hosts, QObject* parent)
    : QObject(parent),
      documents_(documents),
      settings_(settings),
      storage_(storage),
      credentials_(credentials),
      ews_allowed_hosts_(std::move(ews_allowed_hosts)) {}

auto MailWebBridge::getState() -> QString {
  const auto documents = LoadDocuments(documents_);
  QJsonObject root = OkObject();
  if (!documents.error.empty()) {
    root.insert(QStringLiteral("error"), QStr(documents.error));
  }
  QJsonArray events;
  for (const auto& event : documents.events) {
    events.append(QJsonObject{
        {QStringLiteral("id"), QStr(event.id)},
        {QStringLiteral("title"), QStr(event.document.title)},
        {QStringLiteral("start"), QStr(event.document.start)},
        {QStringLiteral("end"), QStr(event.document.end)},
        {QStringLiteral("kind"), QStr(document::ToString(event.document.kind))},
        {QStringLiteral("version"), static_cast<qint64>(event.content_version)},
    });
  }
  root.insert(QStringLiteral("events"), events);

  std::string error;
  cppwiki::mail::MailOutbox outbox(OutboxPath(storage_));
  const auto entries = outbox.Load(&error);
  QJsonArray outbox_json;
  for (const auto& entry : entries) {
    outbox_json.append(QJsonObject{
        {QStringLiteral("id"), QStr(entry.id)},
        {QStringLiteral("subject"), QStr(entry.invitation.subject)},
        {QStringLiteral("status"), QStr(entry.status)},
        {QStringLiteral("error"), QStr(entry.error)},
        {QStringLiteral("eventId"), QStr(entry.invitation.event_id)},
        {QStringLiteral("eventTitle"), QStr(entry.invitation.event_title)},
        {QStringLiteral("recipientCount"), static_cast<int>(entry.invitation.recipients.size())},
        {QStringLiteral("createdAt"), QStr(entry.created_at)},
        {QStringLiteral("updatedAt"), QStr(entry.updated_at)},
    });
  }
  root.insert(QStringLiteral("outbox"), outbox_json);
  if (!error.empty()) {
    root.insert(QStringLiteral("error"), QStr(error));
  }
  root.insert(QStringLiteral("organizerConfigured"),
              !settings_.Get("organizer_email").value_or(std::string()).empty());
  return JsonOf(root);
}

auto MailWebBridge::buildInvitation(const QString& event_id) -> QString {
  const auto documents = LoadDocuments(documents_);
  cppwiki::mail::MailInvitation invitation;
  std::string error;
  if (!BuildInvitation(settings_, documents, event_id.toStdString(), &invitation, &error)) {
    return JsonOf(ErrorObject(error));
  }
  auto root = OkObject();
  root.insert(QStringLiteral("invitation"), InvitationToJson(invitation));
  return JsonOf(root);
}

auto MailWebBridge::queueInvitation(const QString& event_id) -> QString {
  const auto documents = LoadDocuments(documents_);
  cppwiki::mail::MailInvitation invitation;
  std::string error;
  if (!BuildInvitation(settings_, documents, event_id.toStdString(), &invitation, &error)) {
    return JsonOf(ErrorObject(error));
  }
  cppwiki::mail::MailOutbox outbox(OutboxPath(storage_));
  const auto id = outbox.Queue(invitation, &error);
  if (!id) {
    return JsonOf(ErrorObject(error));
  }
  auto root = OkObject();
  root.insert(QStringLiteral("id"), QStr(*id));
  return JsonOf(root);
}

auto MailWebBridge::previewOutbox(const QString& entry_id) -> QString {
  std::string error;
  cppwiki::mail::MailOutbox outbox(OutboxPath(storage_));
  const auto entries = outbox.Load(&error);
  if (!error.empty()) {
    return JsonOf(ErrorObject(error));
  }
  const auto found = std::find_if(entries.begin(), entries.end(), [&entry_id](const auto& entry) {
    return entry.id == entry_id.toStdString();
  });
  if (found == entries.end()) {
    return JsonOf(ErrorObject("The selected invitation is no longer in the outbox."));
  }
  auto root = OkObject();
  root.insert(QStringLiteral("id"), QStr(found->id));
  root.insert(QStringLiteral("status"), QStr(found->status));
  root.insert(QStringLiteral("error"), QStr(found->error));
  root.insert(QStringLiteral("invitation"), InvitationToJson(found->invitation));
  return JsonOf(root);
}

auto MailWebBridge::deleteOutbox(const QString& entry_id) -> QString {
  cppwiki::mail::MailOutbox outbox(OutboxPath(storage_));
  std::string error;
  if (!outbox.Remove(entry_id.toStdString(), &error)) {
    return JsonOf(ErrorObject(error));
  }
  return JsonOf(OkObject());
}

auto MailWebBridge::copyText(const QString& text) -> QString {
  if (auto* clipboard = QGuiApplication::clipboard()) {
    clipboard->setText(text);
    return JsonOf(OkObject());
  }
  return JsonOf(ErrorObject("The clipboard is not available."));
}

auto MailWebBridge::saveText(const QString& text, const QString& default_file_name) -> QString {
  const auto path =
      QFileDialog::getSaveFileName(QApplication::activeWindow(), QStringLiteral("Save invitation"),
                                   default_file_name, QStringLiteral("iCalendar (*.ics)"));
  if (path.isEmpty()) {
    auto root = OkObject();
    root.insert(QStringLiteral("cancelled"), true);
    return JsonOf(root);
  }
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    return JsonOf(ErrorObject("Could not write to " + path.toStdString()));
  }
  file.write(text.toUtf8());
  return JsonOf(OkObject());
}

auto MailWebBridge::sendQueued(const QString& request_id) -> void {
  QTimer::singleShot(0, this, [this, request_id]() {
    const auto config = MakeEwsConfig(settings_, credentials_, ews_allowed_hosts_);
    const auto outbox_path = OutboxPath(storage_);
    auto task = [config, outbox_path]() -> QString {
      cppwiki::mail::MailOutbox outbox(outbox_path);
      int sent = 0;
      int failed = 0;
      std::string error;
      if (!cppwiki::mail::SendQueuedEwsInvitations(config, outbox, &sent, &failed, &error)) {
        return JsonOf(ErrorObject(error));
      }
      auto root = OkObject();
      root.insert(QStringLiteral("sent"), sent);
      root.insert(QStringLiteral("failed"), failed);
      return JsonOf(root);
    };
    QThreadPool::globalInstance()->start(
        new MailOperation(QPointer<MailWebBridge>(this), request_id, std::move(task)));
  });
}

auto MailWebBridge::syncCalendar(const QString& request_id) -> void {
  QTimer::singleShot(0, this, [this, request_id]() {
    const auto ews = MakeEwsConfig(settings_, credentials_, ews_allowed_hosts_);
    const auto root_path = storage_.Root();
    cppwiki::mail::EwsCalendarSyncConfig config;
    config.ews = ews;
    config.workspace_id = settings_.Get("calendar_workspace_id").value_or(std::string("default"));
    config.state_path =
        root_path.empty() ? std::filesystem::path() : root_path / "ews_calendar_state.json";
    auto* documents = &documents_;
    auto task = [config, documents]() -> QString {
      std::string error;
      const auto result = cppwiki::mail::SyncEwsCalendar(config, *documents, &error);
      if (!result) {
        return JsonOf(ErrorObject(error));
      }
      auto root = OkObject();
      root.insert(QStringLiteral("imported"), static_cast<qint64>(result->imported));
      root.insert(QStringLiteral("updated"), static_cast<qint64>(result->updated));
      root.insert(QStringLiteral("removed"), static_cast<qint64>(result->removed));
      root.insert(QStringLiteral("skipped"), static_cast<qint64>(result->skipped));
      root.insert(QStringLiteral("conflicts"), static_cast<qint64>(result->conflicts));
      return JsonOf(root);
    };
    QThreadPool::globalInstance()->start(
        new MailOperation(QPointer<MailWebBridge>(this), request_id, std::move(task)));
  });
}

auto MailWebBridge::listMessages(const QString& folder, int offset, int limit,
                                 const QString& request_id) -> void {
  QTimer::singleShot(0, this, [this, folder, offset, limit, request_id]() {
    const auto config = MakeEwsConfig(settings_, credentials_, ews_allowed_hosts_);
    auto task = [config, folder, offset, limit]() -> QString {
      cppwiki::mail::EwsMailFolder parsed_folder;
      if (!cppwiki::mail::ParseEwsMailFolder(folder.toStdString(), &parsed_folder)) {
        return JsonOf(ErrorObject("Unknown mailbox folder."));
      }
      if (offset < 0 || limit <= 0) {
        return JsonOf(ErrorObject("Invalid mailbox page request."));
      }
      cppwiki::mail::EwsMailList list;
      std::string error;
      if (!cppwiki::mail::ListEwsMessages(config, parsed_folder, static_cast<std::uint32_t>(offset),
                                          static_cast<std::uint32_t>(limit), &list, &error)) {
        return JsonOf(ErrorObject(error));
      }
      return JsonOf(MailListToJson(list, parsed_folder));
    };
    QThreadPool::globalInstance()->start(
        new MailOperation(QPointer<MailWebBridge>(this), request_id, std::move(task)));
  });
}

auto MailWebBridge::getMessage(const QString& message_id, const QString& request_id) -> void {
  QTimer::singleShot(0, this, [this, message_id, request_id]() {
    const auto config = MakeEwsConfig(settings_, credentials_, ews_allowed_hosts_);
    auto task = [config, message_id]() -> QString {
      cppwiki::mail::EwsMailDetail detail;
      std::string error;
      if (!cppwiki::mail::GetEwsMessage(config, message_id.toStdString(), &detail, &error)) {
        return JsonOf(ErrorObject(error));
      }
      return JsonOf(MailDetailToJson(detail));
    };
    QThreadPool::globalInstance()->start(
        new MailOperation(QPointer<MailWebBridge>(this), request_id, std::move(task)));
  });
}

auto MailWebBridge::sendMessage(const QString& payload_json, const QString& request_id) -> void {
  QTimer::singleShot(0, this, [this, payload_json, request_id]() {
    const auto config = MakeEwsConfig(settings_, credentials_, ews_allowed_hosts_);
    auto task = [config, payload_json]() -> QString {
      const auto payload = QJsonDocument::fromJson(payload_json.toUtf8()).object();
      cppwiki::mail::EwsMailSendRequest request;
      std::string parse_error;
      if (!ParseRecipients(payload.value(QStringLiteral("to")).toString(), &request.to,
                           &parse_error) ||
          !ParseRecipients(payload.value(QStringLiteral("cc")).toString(), &request.cc,
                           &parse_error) ||
          !ParseRecipients(payload.value(QStringLiteral("bcc")).toString(), &request.bcc,
                           &parse_error)) {
        return JsonOf(ErrorObject(parse_error));
      }
      request.subject = payload.value(QStringLiteral("subject")).toString().toStdString();
      request.body = payload.value(QStringLiteral("body")).toString().toStdString();
      std::string error;
      if (!cppwiki::mail::SendEwsMessage(config, request, &error)) {
        return JsonOf(ErrorObject(error));
      }
      return JsonOf(OkObject());
    };
    QThreadPool::globalInstance()->start(
        new MailOperation(QPointer<MailWebBridge>(this), request_id, std::move(task)));
  });
}

auto MailWebBridge::deleteMessage(const QString& message_id, const QString& request_id) -> void {
  QTimer::singleShot(0, this, [this, message_id, request_id]() {
    const auto config = MakeEwsConfig(settings_, credentials_, ews_allowed_hosts_);
    auto task = [config, message_id]() -> QString {
      std::string error;
      if (!cppwiki::mail::DeleteEwsMessage(config, message_id.toStdString(), &error)) {
        return JsonOf(ErrorObject(error));
      }
      return JsonOf(OkObject());
    };
    QThreadPool::globalInstance()->start(
        new MailOperation(QPointer<MailWebBridge>(this), request_id, std::move(task)));
  });
}

auto MailWebBridge::saveAttachment(const QString& attachment_id, const QString& file_name,
                                   const QString& request_id) -> void {
  const auto path = QFileDialog::getSaveFileName(QApplication::activeWindow(),
                                                 QStringLiteral("Save attachment"), file_name);
  if (path.isEmpty()) {
    QTimer::singleShot(0, this, [this, request_id]() {
      auto root = OkObject();
      root.insert(QStringLiteral("cancelled"), true);
      emit operationFinished(request_id, JsonOf(root));
    });
    return;
  }
  const auto config = MakeEwsConfig(settings_, credentials_, ews_allowed_hosts_);
  QTimer::singleShot(0, this, [this, config, attachment_id, path, request_id]() {
    auto task = [config, attachment_id, path]() -> QString {
      cppwiki::mail::EwsMailAttachmentData attachment;
      std::string error;
      if (!cppwiki::mail::DownloadEwsAttachment(config, attachment_id.toStdString(), &attachment,
                                                &error)) {
        return JsonOf(ErrorObject(error));
      }
      const auto bytes = QByteArray::fromBase64(QByteArray::fromStdString(attachment.base64));
      QFile file(path);
      if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return JsonOf(ErrorObject("Could not write the attachment to " + path.toStdString()));
      }
      if (file.write(bytes) != bytes.size()) {
        return JsonOf(ErrorObject("Could not write the attachment to " + path.toStdString()));
      }
      auto root = OkObject();
      root.insert(QStringLiteral("path"), path);
      root.insert(QStringLiteral("name"), QStr(attachment.name));
      root.insert(QStringLiteral("size"), static_cast<qint64>(bytes.size()));
      return JsonOf(root);
    };
    QThreadPool::globalInstance()->start(
        new MailOperation(QPointer<MailWebBridge>(this), request_id, std::move(task)));
  });
}

auto MailWebBridge::openExternal(const QString& url) -> QString {
  const QUrl parsed(url);
  if (!parsed.isValid() ||
      (parsed.scheme() != QStringLiteral("http") && parsed.scheme() != QStringLiteral("https"))) {
    return JsonOf(ErrorObject("Only http/https links can be opened."));
  }
  if (!QDesktopServices::openUrl(parsed)) {
    return JsonOf(ErrorObject("The browser could not be opened."));
  }
  return JsonOf(OkObject());
}

}  // namespace cppwiki::plugins::mail
