#include "plugins/mail/mail_plugin.h"

#include <QApplication>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QTimer>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "calendar/calendar_service.h"
#include "document/calendar_entities_schema.h"
#include "mail/mail_invitation.h"
#include "mail/mail_outbox.h"
#include "plugins/executor.h"
#include "plugins/host.h"
#include "plugins/mail/mail_web_bridge.h"
#include "plugins/manifest.h"
#include "storage/document_access.h"
#include "storage/file_document_repository.h"

namespace {

namespace calendar = cppwiki::calendar;
namespace document = cppwiki::document;
namespace gui_mail = cppwiki::plugins::mail;
namespace mail = cppwiki::mail;
namespace plugins = cppwiki::plugins;
namespace storage = cppwiki::storage;

void Require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

class TestSettings final : public plugins::IPluginSettings {
 public:
  auto Get(std::string_view key) -> std::optional<std::string> override {
    const auto found = values_.find(std::string(key));
    return found == values_.end() ? std::nullopt : std::optional<std::string>(found->second);
  }
  auto Set(std::string_view key, std::string_view value) -> bool override {
    values_[std::string(key)] = std::string(value);
    return true;
  }

 private:
  std::map<std::string, std::string> values_;
};

class TestStorage final : public plugins::IPluginStorage {
 public:
  explicit TestStorage(std::filesystem::path root) : root_(std::move(root)) {}
  [[nodiscard]] auto Root() const -> std::filesystem::path override {
    return root_;
  }

 private:
  std::filesystem::path root_;
};

class TestCredentials final : public plugins::ICredentials {
 public:
  auto Acquire(std::string_view) -> std::optional<std::string> override {
    return std::nullopt;
  }
};

auto ParseObject(const QString& json) -> QJsonObject {
  return QJsonDocument::fromJson(json.toUtf8()).object();
}

auto MakeRepository(std::string_view name) -> std::shared_ptr<storage::FileDocumentRepository> {
  const auto directory = std::filesystem::temp_directory_path() / std::string(name);
  std::filesystem::remove_all(directory);
  return std::make_shared<storage::FileDocumentRepository>(
      storage::FileDocumentRepositoryOptions{.storage_directory = directory});
}

void TestManifestIncludesConfiguredEwsHostAndCredential() {
  const auto parsed =
      plugins::ParseManifest(plugins::MakeMailPluginManifest({"exchange.example.com"}));
  Require(parsed.manifest.has_value(), "the EWS-enabled mail manifest should parse");
  const auto& permissions = parsed.manifest->permissions;
  Require(permissions.CanReachHost("exchange.example.com") &&
              !permissions.CanReachHost("other.example.com"),
          "only the configured EWS host should be allowed");
  Require(permissions.CanUseCredential("ews-password"),
          "the EWS-enabled manifest should allow the EWS password credential");
  Require(permissions.CanReadKind("calendarEvent") && permissions.CanReadKind("clientProfile") &&
              permissions.CanWriteKind("calendarEvent") && permissions.filesystem_plugin_data,
          "the EWS-enabled manifest should keep the mail core permissions");

  const auto plain = plugins::ParseManifest(plugins::MakeMailPluginManifest({}));
  Require(plain.manifest.has_value() && plain.manifest->permissions.network_hosts.empty() &&
              plain.manifest->permissions.credential_ids.empty(),
          "without an EWS host the mail plugin should keep no network or credential permission");
}

void TestMailWebBridgeReadsStateAndBuildsInvitations() {
  const auto repository = MakeRepository("cppwiki-mail-bridge-test");
  storage::RepositoryDocumentAccess access(repository);
  calendar::CalendarService service(access, "default");
  std::string error;

  document::ClientProfileDocument client;
  client.name = "Alice";
  client.email = "alice@example.com";
  const auto client_id = service.CreateClient(client, &error);
  Require(client_id.has_value(), "the client should be created: " + error);

  document::ColleagueProfileDocument colleague;
  colleague.name = "Bob";
  colleague.email = "bob@example.com";
  const auto colleague_id = service.CreateColleague(colleague, &error);
  Require(colleague_id.has_value(), "the colleague should be created: " + error);

  document::CalendarEventDocument event;
  event.title = "Mail web event";
  event.description = "Shown in the web mail event list";
  event.kind = document::CalendarEventKind::kWork;
  event.start = "2026-01-05T09:00:00";
  event.end = "2026-01-05T10:00:00";
  event.participants = {
      {.type = document::CalendarParticipantType::kClient, .id = *client_id},
      {.type = document::CalendarParticipantType::kColleague, .id = *colleague_id}};
  const auto event_id = service.CreateEvent(event, &error);
  Require(event_id.has_value(), "the event should be created: " + error);

  const auto data_root = std::filesystem::temp_directory_path() / "cppwiki-mail-bridge-data";
  std::filesystem::remove_all(data_root);
  const auto mail_root = data_root / "cppwiki.mail";
  std::filesystem::create_directories(mail_root);

  TestSettings settings;
  settings.Set("organizer_name", "Organizer");
  settings.Set("organizer_email", "organizer@example.com");
  TestStorage storage(mail_root);
  TestCredentials credentials;
  gui_mail::MailWebBridge bridge(access, settings, storage, credentials, {});

  const auto state = ParseObject(bridge.getState());
  Require(state.value(QStringLiteral("ok")).toBool(), "the mail bridge state should succeed");
  Require(state.value(QStringLiteral("events")).toArray().size() == 1,
          "the mail bridge should list the calendar event");
  Require(state.value(QStringLiteral("outbox")).toArray().isEmpty(),
          "the mail bridge outbox should start empty");

  const auto built = ParseObject(bridge.buildInvitation(QString::fromStdString(*event_id)));
  Require(built.value(QStringLiteral("ok")).toBool(), "the mail bridge should build an invitation");
  const auto invitation = built.value(QStringLiteral("invitation")).toObject();
  Require(invitation.value(QStringLiteral("subject"))
              .toString()
              .contains(QStringLiteral("Mail web event")),
          "the built invitation should carry the event subject");
  Require(invitation.value(QStringLiteral("recipients")).toArray().size() == 2,
          "the built invitation should resolve the client and colleague recipients");

  const auto queued = ParseObject(bridge.queueInvitation(QString::fromStdString(*event_id)));
  Require(queued.value(QStringLiteral("ok")).toBool(),
          "the mail bridge should queue the invitation");
  const auto entry_id = queued.value(QStringLiteral("id")).toString();
  const auto after_queue = ParseObject(bridge.getState());
  Require(after_queue.value(QStringLiteral("outbox")).toArray().size() == 1,
          "the queued invitation should appear in the bridge state");

  const auto preview = ParseObject(bridge.previewOutbox(entry_id));
  Require(preview.value(QStringLiteral("ok")).toBool() &&
              preview.value(QStringLiteral("invitation"))
                      .toObject()
                      .value(QStringLiteral("eventTitle"))
                      .toString() == QStringLiteral("Mail web event"),
          "previewing the outbox entry should return its invitation");
  Require(ParseObject(bridge.deleteOutbox(entry_id)).value(QStringLiteral("ok")).toBool(),
          "deleting the queued invitation should succeed");
  Require(ParseObject(bridge.getState()).value(QStringLiteral("outbox")).toArray().isEmpty(),
          "the deleted invitation should leave the outbox");
}

void TestAsyncMailOperationCompletesThroughTheSignal() {
  const auto repository = MakeRepository("cppwiki-mail-async-bridge-test");
  storage::RepositoryDocumentAccess access(repository);
  const auto data_root = std::filesystem::temp_directory_path() / "cppwiki-mail-async-data";
  std::filesystem::remove_all(data_root);
  std::filesystem::create_directories(data_root);
  TestSettings settings;
  TestStorage storage(data_root);
  TestCredentials credentials;
  gui_mail::MailWebBridge bridge(access, settings, storage, credentials, {});

  QString received_request;
  QString received_result;
  QEventLoop loop;
  QObject::connect(&bridge, &gui_mail::MailWebBridge::operationFinished, &loop,
                   [&](const QString& request_id, const QString& result_json) {
                     received_request = request_id;
                     received_result = result_json;
                     loop.quit();
                   });
  QTimer::singleShot(5000, &loop, &QEventLoop::quit);
  bridge.syncCalendar(QStringLiteral("sync-request"));
  loop.exec();

  Require(received_request == QStringLiteral("sync-request"),
          "the async sync should report its request id when it completes");
  const auto result = ParseObject(received_result);
  Require(!result.value(QStringLiteral("ok")).toBool() &&
              result.value(QStringLiteral("error")).toString().contains(QStringLiteral("EWS URL")),
          "an unconfigured async sync should complete with a readable error");
}

void TestAsyncMailboxListCompletesThroughTheSignal() {
  const auto repository = MakeRepository("cppwiki-mail-mailbox-bridge-test");
  storage::RepositoryDocumentAccess access(repository);
  const auto data_root = std::filesystem::temp_directory_path() / "cppwiki-mail-mailbox-data";
  std::filesystem::remove_all(data_root);
  std::filesystem::create_directories(data_root);
  TestSettings settings;
  TestStorage storage(data_root);
  TestCredentials credentials;
  gui_mail::MailWebBridge bridge(access, settings, storage, credentials, {});

  QString received_request;
  QString received_result;
  QEventLoop loop;
  QObject::connect(&bridge, &gui_mail::MailWebBridge::operationFinished, &loop,
                   [&](const QString& request_id, const QString& result_json) {
                     received_request = request_id;
                     received_result = result_json;
                     loop.quit();
                   });
  QTimer::singleShot(5000, &loop, &QEventLoop::quit);
  bridge.listMessages(QStringLiteral("inbox"), 0, 30, QStringLiteral("mailbox-list"));
  loop.exec();

  Require(received_request == QStringLiteral("mailbox-list"),
          "the async mailbox list should report its request id when it completes");
  const auto result = ParseObject(received_result);
  Require(!result.value(QStringLiteral("ok")).toBool() &&
              result.value(QStringLiteral("error")).toString().contains(QStringLiteral("EWS URL")),
          "an unconfigured mailbox list should complete with a readable error");
}

void TestAsyncMailboxSendValidatesRecipients() {
  const auto repository = MakeRepository("cppwiki-mail-send-bridge-test");
  storage::RepositoryDocumentAccess access(repository);
  const auto data_root = std::filesystem::temp_directory_path() / "cppwiki-mail-send-data";
  std::filesystem::remove_all(data_root);
  std::filesystem::create_directories(data_root);
  TestSettings settings;
  TestStorage storage(data_root);
  TestCredentials credentials;
  gui_mail::MailWebBridge bridge(access, settings, storage, credentials, {});

  QString received_request;
  QString received_result;
  QEventLoop loop;
  QObject::connect(&bridge, &gui_mail::MailWebBridge::operationFinished, &loop,
                   [&](const QString& request_id, const QString& result_json) {
                     received_request = request_id;
                     received_result = result_json;
                     loop.quit();
                   });
  QTimer::singleShot(5000, &loop, &QEventLoop::quit);
  bridge.sendMessage(QStringLiteral("{\"to\":\"not-an-email\",\"subject\":\"x\"}"),
                     QStringLiteral("mailbox-send"));
  loop.exec();

  Require(received_request == QStringLiteral("mailbox-send"),
          "the async mailbox send should report its request id when it completes");
  const auto result = ParseObject(received_result);
  Require(!result.value(QStringLiteral("ok")).toBool() &&
              result.value(QStringLiteral("error"))
                  .toString()
                  .contains(QStringLiteral("Invalid email")),
          "an invalid recipient should fail before an EWS request");
}

void TestMailPluginRegistersAndStarts() {
  const auto repository = MakeRepository("cppwiki-mail-plugin-register-test");
  storage::RepositoryDocumentAccess access(repository);
  plugins::InlineExecutor executor;
  plugins::PlatformServices services;
  services.documents = &access;
  plugins::PluginHost host(executor, services);
  Require(plugins::RegisterMailPlugin(host).empty(), "the mail plugin should register");
  host.LoadAll();
  host.StartAll();
  Require(host.State(plugins::kMailPluginId) == plugins::PluginState::kStarted,
          "the mail plugin should start");
  host.StopAll();
}

}  // namespace

int main(int argc, char** argv) {
  qputenv("QT_QPA_PLATFORM", QByteArray("offscreen"));
  QApplication application(argc, argv);
  TestManifestIncludesConfiguredEwsHostAndCredential();
  TestMailWebBridgeReadsStateAndBuildsInvitations();
  TestAsyncMailOperationCompletesThroughTheSignal();
  TestAsyncMailboxListCompletesThroughTheSignal();
  TestAsyncMailboxSendValidatesRecipients();
  TestMailPluginRegistersAndStarts();
  std::cout << "mail plugin tests passed\n";
  return EXIT_SUCCESS;
}
