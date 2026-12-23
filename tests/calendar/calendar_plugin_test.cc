#include "plugins/calendar/calendar_plugin.h"

#include <QApplication>
#include <QDate>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextBrowser>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "calendar/calendar_service.h"
#include "document/document_kind_registry.h"
#include "plugins/calendar/calendar_document_viewer.h"
#include "plugins/calendar/calendar_web_bridge.h"
#include "plugins/executor.h"
#include "plugins/host.h"
#include "plugins/manifest.h"
#include "storage/document_access.h"
#include "storage/file_document_repository.h"

namespace {

namespace calendar = cppwiki::calendar;
namespace gui_calendar = cppwiki::plugins::calendar;
namespace document = cppwiki::document;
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

auto ParseObject(const QString& json) -> QJsonObject {
  return QJsonDocument::fromJson(json.toUtf8()).object();
}

auto MakeRepository(std::string_view name) -> std::shared_ptr<storage::FileDocumentRepository> {
  const auto directory = std::filesystem::temp_directory_path() / std::string(name);
  std::filesystem::remove_all(directory);
  return std::make_shared<storage::FileDocumentRepository>(
      storage::FileDocumentRepositoryOptions{.storage_directory = directory});
}

void TestManifest() {
  const auto parsed = plugins::ParseManifest(plugins::kCalendarPluginManifest);
  Require(parsed.manifest.has_value(), "the calendar manifest should parse");
  Require(parsed.manifest->kind == plugins::PluginKind::kView,
          "the calendar plugin should be a view plugin");
  Require(parsed.manifest->contributes.size() == 1 &&
              parsed.manifest->contributes[0].slot == "rail.mode" &&
              parsed.manifest->contributes[0].id == "calendar" &&
              parsed.manifest->contributes[0].surface == plugins::SurfaceKind::kNative,
          "the calendar plugin should contribute a native calendar rail mode");
  const auto& permissions = parsed.manifest->permissions;
  for (const auto* kind :
       {"calendarEvent", "clientProfile", "colleagueProfile", "colleagueGroup"}) {
    Require(permissions.CanReadKind(kind) && permissions.CanWriteKind(kind),
            "the calendar plugin should declare its domain document kinds");
  }
  Require(!permissions.CanReachHost("saleswiki.raftds.com") && permissions.network_hosts.empty() &&
              permissions.credential_ids.empty(),
          "the calendar plugin should not receive network or credential access");
}

void TestCalendarWebBridgeStateAndEventCreation() {
  const auto repository = MakeRepository("cppwiki-calendar-web-bridge-test");
  storage::RepositoryDocumentAccess access(repository);
  calendar::CalendarService service(access, "default");
  std::string error;

  document::ClientProfileDocument client;
  client.name = "Alice";
  const auto client_id = service.CreateClient(client, &error);
  Require(client_id.has_value(), "the client should be created: " + error);

  document::ColleagueProfileDocument colleague;
  colleague.name = "Bob";
  const auto colleague_id = service.CreateColleague(colleague, &error);
  Require(colleague_id.has_value(), "the colleague should be created: " + error);

  document::ColleagueGroupDocument group;
  group.name = "Team";
  group.member_ids = {*colleague_id};
  const auto group_id = service.CreateGroup(group, &error);
  Require(group_id.has_value(), "the group should be created: " + error);

  document::CalendarEventDocument event;
  event.title = "Web calendar event";
  event.description = "Visible in the web calendar grid";
  event.kind = document::CalendarEventKind::kWork;
  const auto today = QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd")).toStdString();
  event.start = today + "T09:00:00";
  event.end = today + "T10:00:00";
  event.participants = {{.type = document::CalendarParticipantType::kGroup, .id = *group_id}};
  Require(service.CreateEvent(event, &error).has_value(), "the event should be created: " + error);

  TestSettings settings;
  gui_calendar::CalendarWebBridge bridge(access, settings);
  const auto state = ParseObject(bridge.getState());
  Require(state.value(QStringLiteral("ok")).toBool(), "the calendar bridge state should succeed");
  Require(state.value(QStringLiteral("days")).toArray().size() == 42,
          "the calendar bridge should return a six-week grid");
  Require(state.value(QStringLiteral("clients")).toArray().size() == 1 &&
              state.value(QStringLiteral("colleagues")).toArray().size() == 1 &&
              state.value(QStringLiteral("groups")).toArray().size() == 1,
          "the calendar bridge should include the contact lists");
  bool found = false;
  for (const auto& day : state.value(QStringLiteral("days")).toArray()) {
    for (const auto& occurrence : day.toObject().value(QStringLiteral("occurrences")).toArray()) {
      if (occurrence.toObject().value(QStringLiteral("title")).toString() ==
          QStringLiteral("Web calendar event")) {
        found = true;
        Require(occurrence.toObject()
                    .value(QStringLiteral("participants"))
                    .toString()
                    .contains(QStringLiteral("Team")),
                "a group participant should be summarized in the occurrence");
      }
    }
  }
  Require(found, "the calendar month grid should contain the event title");

  const auto template_result = ParseObject(bridge.newEvent());
  Require(template_result.value(QStringLiteral("ok")).toBool(),
          "the bridge should provide a new-event template");
  auto created_event = template_result.value(QStringLiteral("event")).toObject();
  created_event.insert(QStringLiteral("title"), QStringLiteral("Bridge-created event"));
  const auto created = ParseObject(bridge.createEvent(
      QString::fromUtf8(QJsonDocument(created_event).toJson(QJsonDocument::Compact))));
  Require(created.value(QStringLiteral("ok")).toBool() &&
              !created.value(QStringLiteral("id")).toString().isEmpty(),
          "creating an event through the bridge should succeed");
  Require(ParseObject(bridge.getState())
              .value(QStringLiteral("summary"))
              .toString()
              .startsWith(QStringLiteral("2 event document(s)")),
          "the created event should be visible in the next bridge state");
}

void TestCalendarPluginRegistersAndStarts() {
  const auto repository = MakeRepository("cppwiki-calendar-plugin-register-test");
  storage::RepositoryDocumentAccess access(repository);
  plugins::InlineExecutor executor;
  plugins::PlatformServices services;
  services.documents = &access;
  plugins::PluginHost host(executor, services);
  Require(plugins::RegisterCalendarPlugin(host).empty(), "the calendar plugin should register");
  host.LoadAll();
  host.StartAll();
  Require(host.State(plugins::kCalendarPluginId) == plugins::PluginState::kStarted,
          "the calendar plugin should start");
  host.StopAll();
}

void TestReadOnlyDocumentViewerRegistration() {
  gui_calendar::RegisterCalendarDocumentEditors();
  const auto& registry = document::DocumentKindRegistry::Default();
  for (const auto kind :
       {document::DocumentKind::kCalendarEvent, document::DocumentKind::kClientProfile,
        document::DocumentKind::kColleagueProfile, document::DocumentKind::kColleagueGroup}) {
    const auto* descriptor = registry.Find(kind);
    Require(descriptor != nullptr && descriptor->editor_factory != nullptr,
            "each calendar document kind should get a read-only native viewer");
  }
}

void TestReadOnlyDocumentViewer() {
  document::CalendarEventDocument event;
  event.title = "Read-only event";
  event.description = "Calendar event viewer text";
  event.start = "2026-01-05T09:00:00";
  event.end = "2026-01-05T10:00:00";
  gui_calendar::CalendarDocumentViewer viewer(
      std::string(document::DocumentKind::kCalendarEvent.key()));
  viewer.Load(document::SerializeCalendarEventDocument(event));
  auto* text = viewer.Widget()->findChild<QTextBrowser*>(QStringLiteral("calendarDocumentViewer"));
  Require(text != nullptr && text->toPlainText().contains(QStringLiteral("Read-only event")) &&
              text->toPlainText().contains(QStringLiteral("Calendar event viewer text")),
          "the document viewer should render calendar event details");
}

}  // namespace

int main(int argc, char* argv[]) {
  qputenv("QT_QPA_PLATFORM", QByteArray("offscreen"));
  QApplication application(argc, argv);
  TestManifest();
  TestCalendarWebBridgeStateAndEventCreation();
  TestCalendarPluginRegistersAndStarts();
  TestReadOnlyDocumentViewerRegistration();
  TestReadOnlyDocumentViewer();
  std::cout << "calendar plugin tests passed\n";
  return EXIT_SUCCESS;
}
