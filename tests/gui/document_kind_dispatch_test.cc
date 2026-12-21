#include <QApplication>
#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLayout>
#include <QPoint>
#include <QPushButton>
#include <QStackedWidget>
#include <QWidget>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "document/document_kind_editor.h"
#include "document/document_kind_registry.h"
#include "gui/document_context_menu.h"
#include "gui/document_editor_host.h"
#include "gui/document_file_exchange.h"
#include "gui/document_tree_model.h"

namespace {

namespace document = cppwiki::document;
namespace gui = cppwiki::gui;
namespace exchange = cppwiki::gui::document_file_exchange;

void Require(bool condition, const char* message) {
  if (!condition) {
    std::cerr << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

const char* const kWikiPageIcon = ":/cppwiki/icons/document-wiki-page.svg";

// A native editor that only records what the host does with it.
class FakeEditor final : public document::DocumentKindEditor {
 public:
  static inline int destroyed = 0;

  explicit FakeEditor(QWidget* parent) : widget_(new QWidget(parent)) {}

  ~FakeEditor() override {
    ++destroyed;
  }

  [[nodiscard]] auto Widget() const -> QWidget* override {
    return widget_;
  }

  void Load(const QByteArray& raw_snapshot_json) override {
    loaded = raw_snapshot_json;
  }

  // Differs from what was loaded, so a test can tell the editor's content from the host's.
  [[nodiscard]] auto Snapshot() const -> QByteArray override {
    return loaded + "|snapshot";
  }

  void SetEditedHandler(std::function<void()> handler) override {
    edited_handler = std::move(handler);
  }

  QWidget* widget_ = nullptr;
  QByteArray loaded;
  std::function<void()> edited_handler;
};

// Kinds nothing in production knows about. The keys must outlive the DocumentKind values that
// name them.
const std::string kMeetingKey = "meetingFixture";
const std::string kDailyLogKey = "dailyLog";
const std::string kBrokenEditorKey = "brokenEditor";

auto MakeBaseDescriptor(std::string key, std::string display_name)
    -> document::DocumentKindDescriptor {
  return document::DocumentKindDescriptor{
      .key = std::move(key),
      .display_name = std::move(display_name),
      .user_creatable = true,
      .validator = &document::DocumentValidator::ValidateWellFormedJsonSnapshot,
      .payload = document::DocumentKindPayload::kRawJson,
      .make_empty_snapshot = [](std::string_view, std::string_view) { return QByteArray("{}"); },
      .file_exchange = document::DocumentKindFileExchange{},
      .icon_resource_path = {},
      .property_catalog = {},
      .editor_factory = nullptr,
  };
}

auto MakeMeetingDescriptor() -> document::DocumentKindDescriptor {
  auto descriptor = MakeBaseDescriptor(kMeetingKey, "Meeting record");
  descriptor.file_exchange = document::DocumentKindFileExchange{
      .export_extension = "meeting",
      .import_extensions = {"meeting"},
      .dialog_name_filter = "Meeting record (*.meeting)",
      .sniff_content =
          [](const QJsonDocument& content) { return content.object().value("phrases").isArray(); },
      .sniff_order = 5,
      .import_handling = document::ImportContentHandling::kStoreRawText,
  };
  descriptor.icon_resource_path = ":/cppwiki/icons/document-meeting.svg";
  descriptor.editor_factory = [](QWidget* parent) {
    return std::unique_ptr<document::DocumentKindEditor>(new FakeEditor(parent));
  };
  return descriptor;
}

// Recognised by file extension alone, not created by hand, no icon and no native editor.
auto MakeDailyLogDescriptor() -> document::DocumentKindDescriptor {
  auto descriptor = MakeBaseDescriptor(kDailyLogKey, "Daily log");
  descriptor.user_creatable = false;
  descriptor.file_exchange.import_extensions = {"daylog"};
  return descriptor;
}

// A kind whose editor factory fails to produce an editor.
auto MakeBrokenEditorDescriptor() -> document::DocumentKindDescriptor {
  auto descriptor = MakeBaseDescriptor(kBrokenEditorKey, "Broken editor");
  descriptor.editor_factory = [](QWidget*) -> std::unique_ptr<document::DocumentKindEditor> {
    return nullptr;
  };
  return descriptor;
}

// Registers the kinds above in the default registry for the lifetime of the object: production
// code resolves kinds there, so this is what "a kind added without touching production code"
// looks like from its point of view.
class TestKinds {
 public:
  TestKinds() {
    auto& registry = document::DocumentKindRegistry::Default();
    Require(!registry.Register(MakeMeetingDescriptor()), "the test's meeting kind should register");
    Require(!registry.Register(MakeDailyLogDescriptor()),
            "the test's daily log kind should register");
    Require(!registry.Register(MakeBrokenEditorDescriptor()),
            "the test's broken-editor kind should register");
    meeting = registry.FromKey(kMeetingKey);
    daily_log = registry.FromKey(kDailyLogKey);
    broken_editor = registry.FromKey(kBrokenEditorKey);
  }

  TestKinds(const TestKinds&) = delete;
  auto operator=(const TestKinds&) -> TestKinds& = delete;

  ~TestKinds() {
    auto& registry = document::DocumentKindRegistry::Default();
    static_cast<void>(registry.Unregister(kMeetingKey));
    static_cast<void>(registry.Unregister(kDailyLogKey));
    static_cast<void>(registry.Unregister(kBrokenEditorKey));
  }

  document::DocumentKind meeting;
  document::DocumentKind daily_log;
  document::DocumentKind broken_editor;
};

QPushButton* FindButtonByText(gui::DocumentContextMenu& menu, const QString& text) {
  for (auto* button : menu.findChildren<QPushButton*>()) {
    if (button->text().trimmed() == text) {
      return button;
    }
  }
  return nullptr;
}

auto MakeSummary(std::string id, document::DocumentKind kind) -> cppwiki::storage::DocumentSummary {
  auto summary = cppwiki::storage::DocumentSummary{};
  summary.id = std::move(id);
  summary.kind = kind;
  summary.title = summary.id;
  summary.workspace_id = "default";
  return summary;
}

// --- Before any extra kind exists, the built-ins behave exactly as with the enum ---

void TestBuiltInFileExchangeIsUnchanged() {
  using document::DocumentKind;

  Require(exchange::ImportAnyKindNameFilter() ==
              QStringLiteral("All supported files (*.ipynb *.excalidraw *.json *.md *.markdown);;"
                             "Jupyter Notebook (*.ipynb);;"
                             "Excalidraw scene (*.excalidraw);;"
                             "OpenAPI spec (*.json);;"
                             "Project board (*.json);;"
                             "Markdown (*.md *.markdown)"),
          "the Import dialog filter for the built-in kinds should be unchanged");

  Require(
      exchange::FileExtensionForKind(DocumentKind::kJupyterNotebook) == QStringLiteral("ipynb") &&
          exchange::FileExtensionForKind(DocumentKind::kExcalidrawCanvas) ==
              QStringLiteral("excalidraw") &&
          exchange::FileExtensionForKind(DocumentKind::kOpenApiSpec) == QStringLiteral("json") &&
          exchange::FileExtensionForKind(DocumentKind::kProjectBoard) == QStringLiteral("json"),
      "built-in export extensions should be unchanged");
  Require(exchange::FileExtensionForKind(DocumentKind::kWikiPage).isEmpty(),
          "a wiki page should have no file form");
  Require(exchange::FileDialogNameFilterForKind(DocumentKind::kJupyterNotebook) ==
              QStringLiteral("Jupyter Notebook (*.ipynb)"),
          "a built-in export filter should be unchanged");

  Require(exchange::DetectImportableDocumentKind(
              QStringLiteral("x.txt"),
              QStringLiteral(R"({"cells":[],"metadata":{},"nbformat":4,"nbformat_minor":5})")) ==
              DocumentKind::kJupyterNotebook,
          "nbformat content should import as a notebook whatever the file is called");
  Require(exchange::DetectImportableDocumentKind(
              QStringLiteral("x.ipynb"),
              QStringLiteral(R"({"type":"excalidraw","elements":[],"appState":{},"files":{}})")) ==
              DocumentKind::kExcalidrawCanvas,
          "an Excalidraw scene should import as a canvas");
  Require(exchange::DetectImportableDocumentKind(QStringLiteral("x.json"),
                                                 QStringLiteral(R"({"swagger":"2.0"})")) ==
              DocumentKind::kOpenApiSpec,
          "a Swagger document should import as an OpenAPI spec");
  Require(exchange::DetectImportableDocumentKind(QStringLiteral("x.json"),
                                                 QStringLiteral(R"({"tasks":[],"columns":[]})")) ==
              DocumentKind::kProjectBoard,
          "a board should import as a project board");
  Require(
      exchange::DetectImportableDocumentKind(QStringLiteral("README.MARKDOWN"),
                                             QStringLiteral("# Title")) == DocumentKind::kWikiPage,
      "a Markdown file should import as a wiki page, whatever its case");
  Require(
      exchange::DetectImportableDocumentKind(QStringLiteral("x.txt"), QStringLiteral("just text"))
              .has_value() == false,
      "a file no kind claims should not import");
}

void TestBuiltInKindsKeepTheirMenuEntriesAndIcons() {
  gui::DocumentContextMenu menu({.can_move_up = false, .can_move_down = false});
  menu.ShowAt(QPoint(0, 0));
  FindButtonByText(menu, QStringLiteral("New document"))->click();

  const char* const expected[] = {"Wiki page", "Jupyter notebook", "Excalidraw canvas",
                                  "OpenAPI spec", "Project board"};
  for (const auto* text : expected) {
    auto* button = FindButtonByText(menu, QString::fromUtf8(text));
    Require(button != nullptr && button->isVisible(), "a built-in kind should stay in the menu");
  }
  // A task exists as a kind but is not created by hand.
  Require(FindButtonByText(menu, QStringLiteral("Task")) == nullptr,
          "a task should not be offered in the New document menu");
  Require(FindButtonByText(menu, QStringLiteral("Meeting record")) == nullptr,
          "a meeting record is created by calls, not offered in the New document menu");
  Require(FindButtonByText(menu, QStringLiteral("Markdown page")) == nullptr,
          "an imported markdown page is created by a connector, not offered in the menu");
  for (const auto* text : {"Calendar event", "Client", "Colleague", "Colleague group"}) {
    Require(FindButtonByText(menu, QString::fromUtf8(text)) == nullptr,
            "calendar domain documents are created by the calendar plugin, not the menu");
  }

  Require(gui::DocumentTreeModel::DocumentKindIconResourcePath(document::DocumentKind::kTask) ==
              QString::fromUtf8(kWikiPageIcon),
          "a task should keep the wiki page icon it always fell back to");
  Require(
      gui::DocumentTreeModel::DocumentKindIconResourcePath(document::DocumentKind::kProjectBoard) ==
          QStringLiteral(":/cppwiki/icons/document-project-board.svg"),
      "the project board icon should be unchanged");
}

// --- A kind that only this test registered ---

void TestRegisteredKindGetsItsOwnIconInTheTree(const TestKinds& kinds) {
  Require(gui::DocumentTreeModel::DocumentKindIconResourcePath(kinds.meeting) ==
              QStringLiteral(":/cppwiki/icons/document-meeting.svg"),
          "a registered kind should supply its own tree icon");
  Require(gui::DocumentTreeModel::DocumentKindIconResourcePath(kinds.daily_log) ==
              QString::fromUtf8(kWikiPageIcon),
          "a registered kind without an icon should use the wiki page icon");

  gui::DocumentTreeModel model;
  model.setWorkspaces({QStringLiteral("default")});
  model.setDocuments({MakeSummary("meeting-doc", kinds.meeting)});
  const auto index = model.indexForDocumentId("meeting-doc");
  Require(index.data(gui::DocumentTreeModel::kDocumentKindIconPathRole).toString() ==
              QStringLiteral(":/cppwiki/icons/document-meeting.svg"),
          "the tree should expose the registered kind's icon through the model role");
}

void TestRegisteredKindIsOfferedAndEmittedByTheContextMenu(const TestKinds& kinds) {
  {
    gui::DocumentContextMenu menu({.can_move_up = false, .can_move_down = false});
    menu.ShowAt(QPoint(0, 0));
    FindButtonByText(menu, QStringLiteral("New document"))->click();

    auto* meeting_button = FindButtonByText(menu, QStringLiteral("Meeting record"));
    Require(meeting_button != nullptr && meeting_button->isVisible(),
            "a user-creatable registered kind should be offered in the New document menu");
    Require(FindButtonByText(menu, QStringLiteral("Daily log")) == nullptr,
            "a registered kind that users cannot create by hand should not be offered");

    std::optional<document::DocumentKind> chosen;
    QObject::connect(&menu, &gui::DocumentContextMenu::newDocumentRequested, &menu,
                     [&chosen](document::DocumentKind kind) { chosen = kind; });
    meeting_button->click();

    Require(chosen.has_value() && *chosen == kinds.meeting,
            "choosing a registered kind should emit that kind, resolved from the registry");
  }

  // A kind is offered exactly as long as it is registered. A throwaway kind shows the second
  // half without touching the kinds the other tests still need.
  const std::string temporary_key = "temporaryKind";
  auto& registry = document::DocumentKindRegistry::Default();
  auto temporary = MakeBaseDescriptor(temporary_key, "Temporary kind");
  Require(!registry.Register(std::move(temporary)), "the throwaway kind should register");

  {
    gui::DocumentContextMenu menu({.can_move_up = false, .can_move_down = false});
    menu.ShowAt(QPoint(0, 0));
    FindButtonByText(menu, QStringLiteral("New document"))->click();
    Require(FindButtonByText(menu, QStringLiteral("Temporary kind")) != nullptr,
            "a kind should be offered as soon as it is registered");
  }

  Require(registry.Unregister(temporary_key), "the throwaway kind should unregister");
  gui::DocumentContextMenu menu({.can_move_up = false, .can_move_down = false});
  menu.ShowAt(QPoint(0, 0));
  FindButtonByText(menu, QStringLiteral("New document"))->click();
  Require(FindButtonByText(menu, QStringLiteral("Temporary kind")) == nullptr,
          "an unregistered kind should no longer be offered");
}

void TestRegisteredKindTakesPartInImportAndExport(const TestKinds& kinds) {
  Require(exchange::FileExtensionForKind(kinds.meeting) == QStringLiteral("meeting"),
          "a registered kind should supply its export extension");
  Require(exchange::FileDialogNameFilterForKind(kinds.meeting) ==
              QStringLiteral("Meeting record (*.meeting)"),
          "a registered kind should supply its dialog filter");
  Require(exchange::FileExtensionForKind(kinds.daily_log).isEmpty() &&
              exchange::FileDialogNameFilterForKind(kinds.daily_log).isEmpty(),
          "a registered kind without an export extension should not be exportable");

  Require(
      exchange::ImportAnyKindNameFilter().contains(QStringLiteral("Meeting record (*.meeting)")),
      "a registered kind's files should be offered by the Import dialog");
  Require(exchange::ImportAnyKindNameFilter().contains(QStringLiteral("*.daylog")),
          "a registered kind's extensions should be offered by the Import dialog");

  const auto meeting_json = QStringLiteral(R"({"title":"Weekly","phrases":[]})");
  Require(exchange::DetectImportableDocumentKind(QStringLiteral("x.meeting"), meeting_json) ==
              kinds.meeting,
          "a file with a registered kind's content should import as that kind");
  Require(exchange::DetectImportableDocumentKind(QStringLiteral("notes.md"), meeting_json) ==
              kinds.meeting,
          "content should still win over the file extension for a registered kind");
  Require(exchange::DetectImportableDocumentKind(QStringLiteral("x.daylog"),
                                                 QStringLiteral("anything")) == kinds.daily_log,
          "a registered kind known by extension alone should be tried after every sniffer");

  // Earlier built-in behaviour still holds with the extra kinds registered.
  Require(exchange::DetectImportableDocumentKind(QStringLiteral("board.meeting"),
                                                 QStringLiteral(R"({"tasks":[],"columns":[]})")) ==
              document::DocumentKind::kProjectBoard,
          "a built-in kind should still claim its own content, whatever the file is called");
  Require(exchange::DetectImportableDocumentKind(QStringLiteral("README.md"),
                                                 QStringLiteral("# Title")) ==
              document::DocumentKind::kWikiPage,
          "Markdown should still import as a wiki page");
}

void TestEditorHostShowsTheNativeEditorOfARegisteredKind(const TestKinds& kinds) {
  auto* web_editor = new QWidget();
  const int destroyed_before = FakeEditor::destroyed;

  {
    gui::DocumentEditorHost host(web_editor);
    auto* stack = host.findChild<QStackedWidget*>();
    Require(stack != nullptr && stack->currentWidget() == web_editor,
            "the host should start on the web editor");

    host.resize(640, 480);
    host.show();
    QCoreApplication::processEvents();
    Require(host.layout() != nullptr && host.layout()->indexOf(stack) != -1,
            "the editor stack should be managed by the host layout");
    Require(stack->geometry() == host.rect(),
            "the editor stack should fill the host instead of staying at its default 100x30");
    host.hide();

    Require(host.NativeEditor(kinds.meeting) == nullptr,
            "no native editor should exist before its kind is first shown");

    auto* editor = host.Show(kinds.meeting);
    Require(editor != nullptr && host.NativeEditor(kinds.meeting) == editor,
            "showing a kind with an editor factory should create and return its editor");
    Require(stack->currentWidget() == editor->Widget(), "the kind's editor should be on screen");
    Require(editor->Widget()->parentWidget() == stack,
            "the kind's editor should be parented into the host, never a top-level window");

    editor->Load(QByteArray(R"({"title":"Weekly"})"));
    Require(editor->Snapshot() == QByteArray(R"({"title":"Weekly"}|snapshot)"),
            "content should travel to and from the native editor unchanged");

    document::DocumentKind edited_kind;
    int edited_count = 0;
    QObject::connect(&host, &gui::DocumentEditorHost::documentEdited, &host,
                     [&](document::DocumentKind kind) {
                       edited_kind = kind;
                       ++edited_count;
                     });
    static_cast<FakeEditor*>(editor)->edited_handler();
    Require(edited_count == 1 && edited_kind == kinds.meeting,
            "an edit in the native editor should be reported for its kind");

    Require(host.Show(kinds.meeting) == editor && FakeEditor::destroyed == destroyed_before,
            "showing the same kind again should reuse its editor");

    Require(host.Show(document::DocumentKind::kWikiPage) == nullptr &&
                stack->currentWidget() == web_editor,
            "a kind without an editor factory should show the web editor");
    Require(host.Show(document::DocumentKind::kJupyterNotebook) == nullptr &&
                stack->currentWidget() == web_editor,
            "a built-in kind without a native editor should show the web editor");
    Require(host.Show(kinds.daily_log) == nullptr && stack->currentWidget() == web_editor,
            "a registered kind without an editor factory should show the web editor");

    Require(host.Show(kinds.broken_editor) == nullptr && stack->currentWidget() == web_editor,
            "a factory that produces no editor should leave the kind on the web editor");

    Require(host.Show(kinds.meeting) == editor && stack->currentWidget() == editor->Widget(),
            "switching back to the kind should show its editor again");
  }

  Require(FakeEditor::destroyed == destroyed_before + 1,
          "the host should dispose of the native editors it created");
}

}  // namespace

int main(int argc, char* argv[]) {
  qputenv("QT_QPA_PLATFORM", QByteArray("offscreen"));
  QApplication application(argc, argv);

  TestBuiltInFileExchangeIsUnchanged();
  TestBuiltInKindsKeepTheirMenuEntriesAndIcons();

  {
    const TestKinds kinds;
    TestRegisteredKindGetsItsOwnIconInTheTree(kinds);
    TestRegisteredKindIsOfferedAndEmittedByTheContextMenu(kinds);
    TestRegisteredKindTakesPartInImportAndExport(kinds);
    TestEditorHostShowsTheNativeEditorOfARegisteredKind(kinds);
  }

  std::cout << "cppwiki_document_kind_dispatch_tests passed\n";
  return EXIT_SUCCESS;
}
