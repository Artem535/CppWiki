#include "mail/ews_transport.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QHostAddress>
#include <QString>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "mail/ews_mailbox.h"
#include "mail/mail_invitation.h"
#include "mail/mail_outbox.h"

namespace {

namespace mail = cppwiki::mail;

void Require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

auto SoapEnvelope(const QByteArray& inner) -> QByteArray {
  return QByteArrayLiteral(
             "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
             "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\">"
             "<s:Body>") +
         inner + QByteArrayLiteral("</s:Body></s:Envelope>");
}

auto ResponseFor(const QByteArray& body) -> QByteArray {
  if (body.contains("CreateAttachment")) {
    return SoapEnvelope(QByteArrayLiteral(
        "<m:CreateAttachmentResponse"
        " xmlns:m=\"http://schemas.microsoft.com/exchange/services/2006/messages\""
        " xmlns:t=\"http://schemas.microsoft.com/exchange/services/2006/types\">"
        "<m:ResponseMessages><m:CreateAttachmentResponseMessage ResponseClass=\"Success\">"
        "<m:ResponseCode>NoError</m:ResponseCode>"
        "<m:Attachments><t:FileAttachment><t:AttachmentId Id=\"attachment-1\"/>"
        "</t:FileAttachment></m:Attachments>"
        "</m:CreateAttachmentResponseMessage></m:ResponseMessages>"
        "</m:CreateAttachmentResponse>"));
  }
  if (body.contains("CreateItem")) {
    return SoapEnvelope(QByteArrayLiteral(
        "<m:CreateItemResponse"
        " xmlns:m=\"http://schemas.microsoft.com/exchange/services/2006/messages\""
        " xmlns:t=\"http://schemas.microsoft.com/exchange/services/2006/types\">"
        "<m:ResponseMessages><m:CreateItemResponseMessage ResponseClass=\"Success\">"
        "<m:ResponseCode>NoError</m:ResponseCode><m:Items><t:Message>"
        "<t:ItemId Id=\"draft-1\" ChangeKey=\"change-1\"/>"
        "</t:Message></m:Items></m:CreateItemResponseMessage></m:ResponseMessages>"
        "</m:CreateItemResponse>"));
  }
  if (body.contains("DeleteItem")) {
    return SoapEnvelope(QByteArrayLiteral(
        "<m:DeleteItemResponse"
        " xmlns:m=\"http://schemas.microsoft.com/exchange/services/2006/messages\""
        " xmlns:t=\"http://schemas.microsoft.com/exchange/services/2006/types\">"
        "<m:ResponseMessages><m:DeleteItemResponseMessage ResponseClass=\"Success\">"
        "<m:ResponseCode>NoError</m:ResponseCode>"
        "</m:DeleteItemResponseMessage></m:ResponseMessages>"
        "</m:DeleteItemResponse>"));
  }
  if (body.contains("SendItem")) {
    return SoapEnvelope(QByteArrayLiteral(
        "<m:SendItemResponse"
        " xmlns:m=\"http://schemas.microsoft.com/exchange/services/2006/messages\""
        " xmlns:t=\"http://schemas.microsoft.com/exchange/services/2006/types\">"
        "<m:ResponseMessages><m:SendItemResponseMessage ResponseClass=\"Success\">"
        "<m:ResponseCode>NoError</m:ResponseCode></m:SendItemResponseMessage>"
        "</m:ResponseMessages></m:SendItemResponse>"));
  }
  return SoapEnvelope(
      QByteArrayLiteral("<m:Response"
                        " xmlns:m=\"http://schemas.microsoft.com/exchange/services/2006/messages\""
                        " xmlns:t=\"http://schemas.microsoft.com/exchange/services/2006/types\">"
                        "<m:ResponseMessages><m:ResponseMessage ResponseClass=\"Error\">"
                        "<m:ResponseCode>ErrorInternalServerError</m:ResponseCode>"
                        "<m:MessageText>unsupported stub operation</m:MessageText>"
                        "</m:ResponseMessage></m:ResponseMessages></m:Response>"));
}

auto ParseContentLength(const QByteArray& headers) -> int {
  for (const auto& line : headers.split('\n')) {
    const auto lower = line.trimmed().toLower();
    if (lower.startsWith("content-length:")) {
      return lower.mid(static_cast<int>(std::string("content-length:").size())).trimmed().toInt();
    }
  }
  return -1;
}

class EwsStub final {
 public:
  explicit EwsStub(bool fail = false) : fail_(fail) {
    server_.listen(QHostAddress::LocalHost, 0);
    QObject::connect(&server_, &QTcpServer::newConnection, &server_, [this] {
      while (auto* socket = server_.nextPendingConnection()) {
        auto buffer = std::make_shared<QByteArray>();
        QObject::connect(socket, &QTcpSocket::readyRead, &server_, [this, socket, buffer] {
          buffer->append(socket->readAll());
          const auto header_end = buffer->indexOf("\r\n\r\n");
          if (header_end < 0) {
            return;
          }
          const auto content_length = ParseContentLength(buffer->left(header_end));
          if (content_length < 0 || buffer->size() < header_end + 4 + content_length) {
            return;
          }
          const auto body = buffer->mid(header_end + 4, content_length);
          {
            std::lock_guard lock(mutex_);
            requests_.push_back(body);
          }
          const auto response = fail_ ? SoapEnvelope(QByteArrayLiteral(
                                            "<s:Fault><faultcode>s:Client</faultcode>"
                                            "<faultstring>stub failure</faultstring></s:Fault>"))
                                      : ResponseFor(body);
          const auto status =
              fail_ ? QByteArrayLiteral("500 Internal Server Error") : QByteArrayLiteral("200 OK");
          const auto http = QByteArrayLiteral("HTTP/1.1 ") + status +
                            QByteArrayLiteral(
                                "\r\n"
                                "Content-Type: text/xml; charset=utf-8\r\n"
                                "Connection: close\r\n"
                                "Content-Length: ") +
                            QByteArray::number(response.size()) + QByteArrayLiteral("\r\n\r\n") +
                            response;
          socket->write(http);
          socket->flush();
          socket->disconnectFromHost();
        });
        QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
      }
    });
  }

  [[nodiscard]] auto Url() const -> std::string {
    return std::string("http://127.0.0.1:") + std::to_string(server_.serverPort()) +
           "/EWS/Exchange.asmx";
  }

  [[nodiscard]] auto Requests() const -> std::vector<QByteArray> {
    std::lock_guard lock(mutex_);
    return requests_;
  }

 private:
  QTcpServer server_;
  bool fail_ = false;
  mutable std::mutex mutex_;
  std::vector<QByteArray> requests_;
};

auto MakeInvitation() -> mail::MailInvitation {
  mail::MailInvitation invitation;
  invitation.event_id = "event-1";
  invitation.event_title = "Client session";
  invitation.subject = "Invitation: Client session";
  invitation.body = "Please join the client session.";
  invitation.ics =
      "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nMETHOD:REQUEST\r\n"
      "BEGIN:VEVENT\r\nUID:event-1@cppwiki\r\nSUMMARY:Client session\r\n"
      "DTSTART:20260105T090000\r\nDTEND:20260105T100000\r\n"
      "END:VEVENT\r\nEND:VCALENDAR\r\n";
  invitation.recipients = {{.email = "alice@example.com", .name = "Alice"}};
  invitation.organizer_email = "organizer@example.com";
  invitation.organizer_name = "Organizer";
  return invitation;
}

auto MakeConfig(const std::string& url) -> mail::EwsConfig {
  mail::EwsConfig config;
  config.url = url;
  config.domain = "EXAMPLE";
  config.username = "user";
  config.password = "super-secret-password";
  config.auth = "basic";
  config.allowed_hosts = {"127.0.0.1"};
  return config;
}

void TestBasicLoginName() {
  auto config = MakeConfig("https://exchange.example.com/EWS/Exchange.asmx");
  config.username = "user";
  config.domain = "EXAMPLE";
  Require(mail::EwsBasicLoginName(config) == "EXAMPLE\\user",
          "Basic auth should prepend the configured domain");
  config.username = "EXAMPLE\\user";
  Require(mail::EwsBasicLoginName(config) == "EXAMPLE\\user",
          "Basic auth should not duplicate an explicit domain");
  config.username = "user@example.com";
  Require(mail::EwsBasicLoginName(config) == "user@example.com",
          "Basic auth should not prepend a domain to a UPN");
}

void TestConfigValidation() {
  std::string error;
  auto config = MakeConfig("https://exchange.example.com/EWS/Exchange.asmx");
  config.allowed_hosts = {"exchange.example.com"};
  Require(mail::ValidateEwsConfig(config, &error), "a valid EWS config should validate");

  config.allowed_hosts = {"other.example.com"};
  error.clear();
  Require(
      !mail::ValidateEwsConfig(config, &error) && error.find("not allowed") != std::string::npos,
      "an EWS host outside the runtime allowlist should be rejected");

  config = MakeConfig("http://exchange.example.com/EWS/Exchange.asmx");
  config.allowed_hosts = {"exchange.example.com"};
  config.password.clear();
  error.clear();
  Require(!mail::ValidateEwsConfig(config, &error) && error.find("password") != std::string::npos,
          "a missing EWS password should be rejected before sending");
}

void RunAgainstStub(const std::function<bool(const mail::EwsConfig&, std::string*)>& operation,
                    const std::function<void(const std::vector<QByteArray>&)>& verify,
                    bool stub_fail = false) {
  EwsStub stub(stub_fail);
  const auto config = MakeConfig(stub.Url());
  std::atomic<bool> finished{false};
  bool success = false;
  std::string error;
  std::thread worker([&] {
    success = operation(config, &error);
    finished.store(true);
  });
  QCoreApplication* application = QCoreApplication::instance();
  QTimer poll;
  QObject::connect(&poll, &QTimer::timeout, application, [&] {
    if (finished.load()) {
      application->quit();
    }
  });
  QTimer::singleShot(10000, application, [&] {
    if (!finished.load()) {
      std::cerr << "FAIL: EWS local stub timed out\n";
      std::exit(EXIT_FAILURE);
    }
  });
  poll.start(5);
  application->exec();
  poll.stop();
  worker.join();
  Require(success, "the EWS send operation should succeed: " + error);
  verify(stub.Requests());
}

void TestMailboxFolderKeysAndValidation() {
  mail::EwsMailFolder folder = mail::EwsMailFolder::kDeleted;
  Require(mail::ParseEwsMailFolder("inbox", &folder) && folder == mail::EwsMailFolder::kInbox,
          "inbox should parse as the inbox folder");
  Require(mail::ParseEwsMailFolder("sent", &folder) && folder == mail::EwsMailFolder::kSent,
          "sent should parse as the sent folder");
  Require(mail::ParseEwsMailFolder("drafts", &folder) && folder == mail::EwsMailFolder::kDrafts,
          "drafts should parse as the drafts folder");
  Require(mail::ParseEwsMailFolder("deleted", &folder) && folder == mail::EwsMailFolder::kDeleted,
          "deleted should parse as the deleted folder");
  Require(!mail::ParseEwsMailFolder("unknown", &folder),
          "an unknown mailbox folder key should be rejected");

  auto config = MakeConfig("https://exchange.example.com/EWS/Exchange.asmx");
  config.allowed_hosts = {"exchange.example.com"};
  mail::EwsMailSendRequest request;
  request.subject = "No recipients";
  std::string error;
  Require(!mail::SendEwsMessage(config, request, &error) &&
              error.find("recipient") != std::string::npos,
          "sending without a recipient should fail before an EWS request");

  mail::EwsMailList list;
  error.clear();
  Require(!mail::ListEwsMessages(config, mail::EwsMailFolder::kInbox, 0, 0, &list, &error) &&
              error.find("page size") != std::string::npos,
          "an invalid mailbox page size should be rejected");
}

void TestSendMailAgainstLocalStub() {
  RunAgainstStub(
      [](const mail::EwsConfig& config, std::string* error) {
        mail::EwsMailSendRequest request;
        request.to = {{.name = "Alice", .email = "alice@example.com"}};
        request.cc = {{.name = "Bob", .email = "bob@example.com"}};
        request.subject = "Mail client subject";
        request.body = "Hello from the mailbox client";
        return mail::SendEwsMessage(config, request, error);
      },
      [](const std::vector<QByteArray>& requests) {
        bool create_item_has_mail = false;
        for (const auto& body : requests) {
          if (body.contains("CreateItem") && body.contains("Mail client subject") &&
              body.contains("alice@example.com") &&
              body.contains("Hello from the mailbox "
                            "client")) {
            create_item_has_mail = true;
          }
        }
        Require(create_item_has_mail,
                "CreateItem should carry the mail subject, recipient and body");
      });
}

void TestSendInvitationAgainstLocalStub() {
  RunAgainstStub(
      [](const mail::EwsConfig& config, std::string* error) {
        return mail::SendEwsInvitation(config, MakeInvitation(), error);
      },
      [](const std::vector<QByteArray>& requests) {
        Require(requests.size() >= 3,
                "the stub should receive CreateItem, CreateAttachment, SendItem");
        const auto has = [&requests](const QByteArray& needle) {
          return std::any_of(requests.begin(), requests.end(),
                             [&needle](const QByteArray& body) { return body.contains(needle); });
        };
        Require(has("CreateItem") && has("CreateAttachment") && has("SendItem"),
                "the EWS stub should receive all three SOAP operations");
        bool create_item_has_recipient = false;
        bool attachment_has_name = false;
        for (const auto& body : requests) {
          if (body.contains("CreateItem") && body.contains("Invitation: Client session") &&
              body.contains("alice@example.com")) {
            create_item_has_recipient = true;
          }
          if (body.contains("CreateAttachment") && body.contains("invitation.ics") &&
              body.contains("text/calendar")) {
            attachment_has_name = true;
          }
        }
        Require(create_item_has_recipient, "CreateItem should carry the subject and recipient");
        Require(attachment_has_name, "CreateAttachment should carry the ICS attachment");
      });
}

void TestDeleteMailAgainstLocalStub() {
  RunAgainstStub(
      [](const mail::EwsConfig& config, std::string* error) {
        return mail::DeleteEwsMessage(config, "item-1|change-1", error);
      },
      [](const std::vector<QByteArray>& requests) {
        const auto found = std::any_of(requests.begin(), requests.end(), [](const auto& body) {
          return body.contains("DeleteItem") && body.contains("MoveToDeletedItems");
        });
        Require(found, "DeleteItem should move the message to Deleted Items");
      });
}

void TestQueuedInvitationsUpdateStatus() {
  const auto directory = std::filesystem::temp_directory_path() / "cppwiki-ews-outbox-test";
  std::filesystem::remove_all(directory);
  mail::MailOutbox outbox(directory / "outbox.json");
  std::string error;
  const auto id = outbox.Queue(MakeInvitation(), &error);
  Require(id.has_value(), "the invitation should be queued: " + error);
  RunAgainstStub(
      [&outbox](const mail::EwsConfig& config, std::string* send_error) {
        int sent = 0;
        int failed = 0;
        return mail::SendQueuedEwsInvitations(config, outbox, &sent, &failed, send_error) &&
               sent == 1 && failed == 0;
      },
      [&outbox](const std::vector<QByteArray>& requests) {
        (void)requests;
        std::string load_error;
        const auto entries = outbox.Load(&load_error);
        Require(entries.size() == 1 && entries[0].status == "sent",
                "the outbox entry should become sent after a successful EWS send");
      });
}

void TestEwsFailureMarksOutboxEntryAsError() {
  const auto directory = std::filesystem::temp_directory_path() / "cppwiki-ews-failure-outbox";
  std::filesystem::remove_all(directory);
  mail::MailOutbox outbox(directory / "outbox.json");
  std::string error;
  const auto id = outbox.Queue(MakeInvitation(), &error);
  Require(id.has_value(), "the invitation should be queued: " + error);
  RunAgainstStub(
      [&outbox](const mail::EwsConfig& config, std::string* send_error) {
        int sent = 0;
        int failed = 0;
        return mail::SendQueuedEwsInvitations(config, outbox, &sent, &failed, send_error) &&
               sent == 0 && failed == 1;
      },
      [&outbox](const std::vector<QByteArray>& requests) {
        (void)requests;
        std::string load_error;
        const auto entries = outbox.Load(&load_error);
        Require(entries.size() == 1 && entries[0].status == "error" && !entries[0].error.empty() &&
                    entries[0].error.find("super-secret-password") == std::string::npos,
                "a failed EWS send should mark the outbox entry as error without leaking the "
                "password");
      },
      true);
}

}  // namespace

int main(int argc, char** argv) {
  QCoreApplication application(argc, argv);
  TestConfigValidation();
  TestBasicLoginName();
  TestMailboxFolderKeysAndValidation();
  TestSendInvitationAgainstLocalStub();
  TestSendMailAgainstLocalStub();
  TestDeleteMailAgainstLocalStub();
  TestQueuedInvitationsUpdateStatus();
  TestEwsFailureMarksOutboxEntryAsError();
  std::cout << "EWS transport tests passed\n";
  return EXIT_SUCCESS;
}
