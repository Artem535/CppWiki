#include "plugins/calendar/calendar_plugin.h"

#include <QApplication>
#include <QDate>
#include <QLabel>
#include <QTableWidget>
#include <QTextBrowser>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>

#include "calendar/calendar_service.h"
#include "document/document_kind_registry.h"
#include "plugins/api/ui.h"
#include "plugins/calendar/calendar_document_viewer.h"
#include "plugins/calendar/calendar_view.h"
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

class TestViewContext final : public plugins::IViewContext {
 public:
  [[nodiscard]] auto PluginId() const -> std::string_view override {
    return "cppwiki.calendar";
  }
  [[nodiscard]] auto ContributionId() const -> std::string_view override {
    return "calendar";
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

void TestPluginActivatesCalendarViewWithEvent() {
  const auto repository = MakeRepository("cppwiki-calendar-plugin-view-test");
  storage::RepositoryDocumentAccess access(repository);
  calendar::CalendarService service(access, "default");
  std::string error;

  document::ClientProfileDocument client;
  client.name = "Alice";
  const auto client_id = service.CreateClient(client, &error);
  Require(client_id.has_value(), "the client should be created: " + error);

  document::CalendarEventDocument event;
  event.title = "Plugin calendar event";
  event.description = "Visible in the calendar month grid";
  event.kind = document::CalendarEventKind::kWork;
  const auto today = QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd")).toStdString();
  event.start = today + "T09:00:00";
  event.end = today + "T10:00:00";
  event.participants = {{.type = document::CalendarParticipantType::kClient, .id = *client_id}};
  Require(service.CreateEvent(event, &error).has_value(),
          "the calendar event should be created: " + error);

  plugins::InlineExecutor executor;
  plugins::PlatformServices services;
  services.documents = &access;
  plugins::PluginHost host(executor, services);
  Require(plugins::RegisterCalendarPlugin(host).empty(), "the calendar plugin should register");
  host.LoadAll();
  host.StartAll();
  Require(host.State(plugins::kCalendarPluginId) == plugins::PluginState::kStarted,
          "the calendar plugin should start");

  TestViewContext context;
  Require(
      host.Ui().Activate(plugins::kCalendarPluginId, plugins::kCalendarRailContributionId, context),
      "the calendar native view should activate");
  const auto* record =
      host.Ui().Find(plugins::kCalendarPluginId, plugins::kCalendarRailContributionId);
  Require(record != nullptr && record->view != nullptr,
          "activation should create the native calendar view");
  auto* view = dynamic_cast<gui_calendar::CalendarView*>(record->view);
  Require(view != nullptr && view->CurrentMonth().isValid(),
          "the native view should be a CalendarView with an initial month");

  auto* month_label = view->findChild<QLabel*>(QStringLiteral("calendarMonthLabel"));
  Require(month_label != nullptr && !month_label->text().isEmpty(),
          "the calendar view should show the month label");
  auto* grid = view->findChild<QTableWidget*>(QStringLiteral("calendarMonthGrid"));
  Require(grid != nullptr && grid->rowCount() == 6 && grid->columnCount() == 7,
          "the calendar view should build a six-week month grid");
  bool found = false;
  for (int row = 0; row < grid->rowCount() && !found; ++row) {
    for (int column = 0; column < grid->columnCount(); ++column) {
      const auto* item = grid->item(row, column);
      if (item != nullptr && item->text().contains(QStringLiteral("Plugin calendar event"))) {
        found = true;
        break;
      }
    }
  }
  Require(found, "the month grid should display the event title");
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

int main(int argc, char** argv) {
  qputenv("QT_QPA_PLATFORM", QByteArray("offscreen"));
  QApplication application(argc, argv);
  TestManifest();
  TestPluginActivatesCalendarViewWithEvent();
  TestReadOnlyDocumentViewerRegistration();
  TestReadOnlyDocumentViewer();
  std::cout << "calendar plugin tests passed\n";
  return EXIT_SUCCESS;
}
