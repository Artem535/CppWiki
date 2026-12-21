#include "plugins/mail/mail_plugin.h"

#include <QApplication>
#include <QListWidget>
#include <QPushButton>
#include <QString>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>

#include "calendar/calendar_service.h"
#include "document/calendar_entities_schema.h"
#include "mail/mail_invitation.h"
#include "mail/mail_outbox.h"
#include "plugins/executor.h"
#include "plugins/host.h"
#include "plugins/mail/mail_view.h"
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

class TestViewContext final : public plugins::IViewContext {
 public:
  [[nodiscard]] auto PluginId() const -> std::string_view override {
    return plugins::kMailPluginId;
  }
  [[nodiscard]] auto ContributionId() const -> std::string_view override {
    return plugins::kMailRailContributionId;
  }
  [[nodiscard]] auto ThemeToken(std::string_view) const -> std::string override {
    return {};
  }
  auto RunCommand(std::string_view, std::string_view) -> bool override {
    return false;
  }
  auto SetSurface(const plugins::SurfaceNode&) -> bool override {
    return false;
  }
};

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
              permissions.filesystem_plugin_data,
          "the EWS-enabled manifest should keep the mail core permissions");

  const auto plain = plugins::ParseManifest(plugins::MakeMailPluginManifest({}));
  Require(plain.manifest.has_value() && plain.manifest->permissions.network_hosts.empty() &&
              plain.manifest->permissions.credential_ids.empty(),
          "without an EWS host the mail plugin should keep no network or credential permission");
}

void TestMailViewShowsEventsAndOutbox() {
  const auto repository = MakeRepository("cppwiki-mail-plugin-view-test");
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
  event.title = "Mail view event";
  event.description = "Shown in the mail event list";
  event.kind = document::CalendarEventKind::kWork;
  event.start = "2026-01-05T09:00:00";
  event.end = "2026-01-05T10:00:00";
  event.participants = {
      {.type = document::CalendarParticipantType::kClient, .id = *client_id},
      {.type = document::CalendarParticipantType::kColleague, .id = *colleague_id}};
  const auto event_id = service.CreateEvent(event, &error);
  Require(event_id.has_value(), "the event should be created: " + error);

  const auto data_root = std::filesystem::temp_directory_path() / "cppwiki-mail-plugin-data-test";
  std::filesystem::remove_all(data_root);
  const auto mail_root = data_root / "cppwiki.mail";
  std::filesystem::create_directories(mail_root);

  const auto invitation = mail::BuildMailInvitation(
      event, *event_id, service.LoadClients(&error), service.LoadColleagues(&error),
      service.LoadGroups(&error), "Organizer", "organizer@example.com", 1, &error);
  Require(invitation.has_value(), "the outbox invitation should build: " + error);
  mail::MailOutbox outbox(mail_root / "outbox.json");
  const auto outbox_id = outbox.Queue(*invitation, &error);
  Require(outbox_id.has_value(), "the outbox invitation should queue: " + error);

  plugins::InlineExecutor executor;
  plugins::PlatformServices services;
  services.documents = &access;
  services.plugin_data_root = data_root;
  plugins::PluginHost host(executor, services);
  Require(plugins::RegisterMailPlugin(host).empty(), "the mail plugin should register");
  host.LoadAll();
  host.StartAll();
  Require(host.State(plugins::kMailPluginId) == plugins::PluginState::kStarted,
          "the mail plugin should start");

  TestViewContext context;
  Require(host.Ui().Activate(plugins::kMailPluginId, plugins::kMailRailContributionId, context),
          "the mail native view should activate");
  const auto* record = host.Ui().Find(plugins::kMailPluginId, plugins::kMailRailContributionId);
  Require(record != nullptr && record->view != nullptr,
          "activation should create the native mail view");
  auto* view = dynamic_cast<gui_mail::MailView*>(record->view);
  Require(view != nullptr, "the native view should be a MailView");

  auto* events = view->findChild<QListWidget*>(QStringLiteral("mailEventList"));
  auto* outbox_list = view->findChild<QListWidget*>(QStringLiteral("mailOutboxList"));
  Require(events != nullptr && outbox_list != nullptr,
          "the mail view should expose event and outbox lists");
  Require(
      events->count() == 1 && events->item(0)->text().contains(QStringLiteral("Mail view event")),
      "the mail view should list calendar events");
  Require(outbox_list->count() == 1 &&
              outbox_list->item(0)->text().contains(QStringLiteral("Invitation: Mail view event")),
          "the mail view should list queued invitations");
  Require(view->findChild<QPushButton*>(QStringLiteral("mailSendQueued")) != nullptr,
          "the mail view should expose the EWS batch send action");
  Require(view->findChild<QPushButton*>(QStringLiteral("mailSyncEwsCalendar")) != nullptr,
          "the mail view should expose the Exchange calendar sync action");
  host.StopAll();
}

}  // namespace

int main(int argc, char** argv) {
  qputenv("QT_QPA_PLATFORM", QByteArray("offscreen"));
  QApplication application(argc, argv);
  TestManifestIncludesConfiguredEwsHostAndCredential();
  TestMailViewShowsEventsAndOutbox();
  std::cout << "mail plugin tests passed\n";
  return EXIT_SUCCESS;
}
