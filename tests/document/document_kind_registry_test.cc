#include "document/document_kind_registry.h"

#include <spdlog/common.h>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <atomic>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

namespace document = cppwiki::document;

void Require(bool condition, std::string_view message) {
  if (!condition) {
    // Not spdlog: a failing check may run while LogCapture owns the default logger.
    std::cerr << "FAIL: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

// A DocumentKind value is only a borrowed view of a key, so the keys of the kinds registered
// below must outlive them.
const std::string kMeetingKey = "meetingFixture";
const std::string kUnknownKey = "unknownKind";
const std::string kRecipeKey = "recipe";
const std::string kChecklistKey = "checklist";

// Captures everything the default logger emits from `warn` up, for the whole scope.
class LogCapture {
 public:
  LogCapture() : logger_(std::make_shared<spdlog::logger>("capture", sink_)) {
    previous_ = spdlog::default_logger();
    logger_->set_level(spdlog::level::warn);
    spdlog::set_default_logger(logger_);
  }

  LogCapture(const LogCapture&) = delete;
  auto operator=(const LogCapture&) -> LogCapture& = delete;

  ~LogCapture() {
    spdlog::set_default_logger(previous_);
  }

  [[nodiscard]] auto Count(std::string_view needle) const -> std::size_t {
    const auto text = stream_.str();
    std::size_t count = 0;
    for (auto found = text.find(needle); found != std::string::npos;
         found = text.find(needle, found + needle.size())) {
      ++count;
    }
    return count;
  }

 private:
  std::ostringstream stream_;
  std::shared_ptr<spdlog::sinks::ostream_sink_mt> sink_ =
      std::make_shared<spdlog::sinks::ostream_sink_mt>(stream_);
  std::shared_ptr<spdlog::logger> logger_;
  std::shared_ptr<spdlog::logger> previous_;
};

// Unregisters the kind in the destructor, so a kind registered for one test never leaks into
// the next one through the default registry.
class ScopedKind {
 public:
  ScopedKind(document::DocumentKindRegistry& registry, document::DocumentKindDescriptor descriptor)
      : registry_(registry), key_(descriptor.key) {
    const auto error = registry_.Register(std::move(descriptor));
    Require(!error, "ScopedKind: the kind should register");
    kind_ = registry_.FromKey(key_);
  }

  ScopedKind(const ScopedKind&) = delete;
  auto operator=(const ScopedKind&) -> ScopedKind& = delete;

  ~ScopedKind() {
    static_cast<void>(registry_.Unregister(key_));
  }

  [[nodiscard]] auto kind() const -> document::DocumentKind {
    return kind_;
  }

 private:
  document::DocumentKindRegistry& registry_;
  std::string key_;
  document::DocumentKind kind_;
};

// A kind nothing in production knows about: its content must be a JSON object with a "title"
// string, and a new document of it starts with that title empty.
auto MakeMeetingDescriptor() -> document::DocumentKindDescriptor {
  return document::DocumentKindDescriptor{
      .key = kMeetingKey,
      .display_name = "Meeting record",
      .user_creatable = true,
      .validator = [](const QByteArray& snapshot_json) -> document::DocumentValidator::Result {
        const auto parsed = QJsonDocument::fromJson(snapshot_json);
        if (!parsed.isObject() || !parsed.object().value("title").isString()) {
          return document::DocumentValidator::Result{
              .document = std::nullopt,
              .snapshot = std::nullopt,
              .raw_snapshot_json = {},
              .error =
                  document::ValidationError{
                      .code = document::ValidationErrorCode::kInvalidRoot,
                      .message = "A meeting record must be an object with a string title.",
                  },
          };
        }
        return document::DocumentValidator::Result{
            .document = std::nullopt,
            .snapshot = std::nullopt,
            .raw_snapshot_json = std::string(snapshot_json.constData(),
                                             static_cast<std::size_t>(snapshot_json.size())),
            .error = std::nullopt,
        };
      },
      .payload = document::DocumentKindPayload::kRawJson,
      .make_empty_snapshot =
          [](std::string_view document_id, std::string_view) {
            return QByteArray(R"({"id":")") +
                   QByteArray(document_id.data(), static_cast<qsizetype>(document_id.size())) +
                   QByteArray(R"(","title":"","phrases":[]})");
          },
      .file_exchange =
          document::DocumentKindFileExchange{
              .export_extension = "meeting",
              .import_extensions = {"meeting"},
              .dialog_name_filter = "Meeting record (*.meeting)",
              .sniff_content =
                  [](const QJsonDocument& content) {
                    return content.object().value("phrases").isArray();
                  },
              .sniff_order = 5,
          },
      .icon_resource_path = ":/cppwiki/icons/document-meeting.svg",
      .property_catalog = {},
      .editor_factory = nullptr,
  };
}

auto MakeImportableDescriptor(std::string key, int sniff_order)
    -> document::DocumentKindDescriptor {
  const auto display_name = std::string("Importable ") + key;
  return document::DocumentKindDescriptor{
      .key = std::move(key),
      .display_name = display_name,
      .user_creatable = true,
      .validator = &document::DocumentValidator::ValidateWellFormedJsonSnapshot,
      .payload = document::DocumentKindPayload::kRawJson,
      .make_empty_snapshot = [](std::string_view, std::string_view) { return QByteArray("{}"); },
      .file_exchange =
          document::DocumentKindFileExchange{
              .export_extension = "data",
              .import_extensions = {"data"},
              .dialog_name_filter = {},
              .sniff_content =
                  [sniff_order](const QJsonDocument& content) {
                    return content.object().value("sniff_order").toInt() == sniff_order;
                  },
              .sniff_order = sniff_order,
          },
      .icon_resource_path = {},
      .property_catalog = {},
      .editor_factory = nullptr,
  };
}

// --- The kind value itself ---

void TestDefaultKindIsTheWikiPage() {
  Require(document::DocumentKind{} == document::DocumentKind::kWikiPage,
          "a default-constructed kind should be the wiki page");
  Require(document::PageMetadata{}.kind == document::DocumentKind::kWikiPage,
          "a page without a kind should be a wiki page");
  Require(document::DocumentKind{} == document::DocumentKindFromKey("wikiPage"),
          "the wiki page constant and the persisted key should name the same kind");
}

void TestBuiltInKeysAreUnchanged() {
  const auto expected = std::vector<std::pair<document::DocumentKind, std::string_view>>{
      {document::DocumentKind::kWikiPage, "wikiPage"},
      {document::DocumentKind::kJupyterNotebook, "jupyterNotebook"},
      {document::DocumentKind::kExcalidrawCanvas, "excalidrawCanvas"},
      {document::DocumentKind::kOpenApiSpec, "openApiSpec"},
      {document::DocumentKind::kProjectBoard, "projectBoard"},
      {document::DocumentKind::kTask, "task"},
      {document::DocumentKind::kMeeting, "meeting"},
      {document::DocumentKind::kMarkdownPage, "markdownPage"},
      {document::DocumentKind::kCalendarEvent, "calendarEvent"},
      {document::DocumentKind::kClientProfile, "clientProfile"},
      {document::DocumentKind::kColleagueProfile, "colleagueProfile"},
      {document::DocumentKind::kColleagueGroup, "colleagueGroup"},
  };
  for (const auto& [kind, key] : expected) {
    Require(kind.key() == key, "a built-in constant should carry its persisted key");
    Require(document::ToDocumentKindKey(kind) == key,
            "ToDocumentKindKey() should return the persisted key");
    Require(document::DocumentKindFromKey(std::string(key)) == kind,
            "DocumentKindFromKey() should resolve a built-in key to its constant");
    Require(document::DocumentKindRegistry::Default().Find(std::string(key)) != nullptr,
            "the default registry should hold every built-in kind");
  }

  const auto& wiki = document::DocumentKind::kWikiPage;
  const auto& notebook = document::DocumentKind::kJupyterNotebook;
  Require(wiki != notebook, "different kinds should not compare equal");
  Require(std::hash<document::DocumentKind>{}(wiki) ==
              std::hash<document::DocumentKind>{}(document::DocumentKind::kWikiPage),
          "equal kinds should hash equal");
}

// --- The default registry ---

void TestDefaultRegistryHoldsTheBuiltInKindsInOrder() {
  const auto kinds = document::DocumentKindRegistry::Default().All();
  const auto keys =
      std::vector<std::string_view>{"wikiPage",      "jupyterNotebook",  "excalidrawCanvas",
                                    "openApiSpec",   "projectBoard",     "task",
                                    "meeting",       "markdownPage",     "calendarEvent",
                                    "clientProfile", "colleagueProfile", "colleagueGroup"};
  Require(kinds.size() == keys.size(),
          "the default registry should hold exactly the built-in kinds");
  for (std::size_t index = 0; index < keys.size(); ++index) {
    Require(kinds[index]->key == keys[index],
            "the default registry should list the built-in kinds in their order");
    Require(kinds[index]->plain_text != nullptr,
            "every built-in kind should expose a plain-text extractor for search");
  }
}

void TestBuiltInDescriptorsDescribeTheKindsAsHandledBefore() {
  const auto& registry = document::DocumentKindRegistry::Default();

  const auto* wiki = registry.Find(document::DocumentKind::kWikiPage);
  const auto* task = registry.Find(document::DocumentKind::kTask);
  const auto* notebook = registry.Find(document::DocumentKind::kJupyterNotebook);
  Require(wiki != nullptr && task != nullptr && notebook != nullptr,
          "built-in descriptors should be registered");

  // A wiki page is BlockNote end to end and has no file form; Import takes Markdown for it.
  Require(wiki->display_name == "Wiki page", "wiki page display name should be unchanged");
  Require(wiki->payload == document::DocumentKindPayload::kBlockArray,
          "a wiki page should travel as a block array");
  Require(wiki->file_exchange.export_extension.empty(), "a wiki page should not be exportable");
  Require(wiki->file_exchange.import_handling == document::ImportContentHandling::kEditorParsesText,
          "imported Markdown should be parsed by the editor");
  Require(wiki->property_catalog.size() == 2, "a wiki page should start with two properties");
  Require(
      wiki->property_catalog.front().name == "Status" &&
          wiki->property_catalog.front().options == std::vector<std::string>{"Draft", "Published"},
      "a wiki page's Status vocabulary should be unchanged");

  // A task is validated as BlockNote but is not created by hand and has no file form.
  Require(!task->user_creatable, "a task should not be offered in the New document menu");
  Require(task->validator != nullptr, "a task should have a validator");
  Require(task->payload == document::DocumentKindPayload::kRawJson,
          "a task should still travel as raw JSON");
  Require(
      task->file_exchange.export_extension.empty() && task->file_exchange.import_extensions.empty(),
      "a task should have no file form");
  Require(task->property_catalog.empty(), "a task should start without properties");

  Require(notebook->display_name == "Jupyter notebook",
          "notebook display name should be unchanged");
  Require(notebook->file_exchange.export_extension == "ipynb",
          "a notebook should export as .ipynb");
  Require(notebook->icon_resource_path == ":/cppwiki/icons/document-jupyter-notebook.svg",
          "the notebook icon should be unchanged");

  const auto* meeting = registry.Find(document::DocumentKind::kMeeting);
  Require(meeting != nullptr, "the meeting record kind should be registered");
  Require(meeting->display_name == "Meeting record", "meeting display name should be set");
  Require(!meeting->user_creatable, "a meeting record is created by calls, not by hand");
  Require(meeting->payload == document::DocumentKindPayload::kRawJson,
          "a meeting record should travel as raw JSON");
  Require(meeting->validator != nullptr && meeting->plain_text != nullptr,
          "a meeting record should have a validator and a plain-text extractor");
  Require(meeting->file_exchange.export_extension.empty() &&
              meeting->file_exchange.import_extensions.empty(),
          "a meeting record should have no file form");
  Require(meeting->property_catalog.size() == 5,
          "a meeting record should declare its five typed properties");

  const auto* markdown = registry.Find(document::DocumentKind::kMarkdownPage);
  Require(markdown != nullptr, "the imported markdown page kind should be registered");
  Require(markdown->display_name == "Markdown page",
          "the imported markdown page display name should be set");
  Require(!markdown->user_creatable,
          "an imported markdown page is created by a connector, not by hand");
  Require(markdown->payload == document::DocumentKindPayload::kRawJson,
          "an imported markdown page should travel as raw JSON");
  Require(markdown->validator != nullptr && markdown->plain_text != nullptr,
          "an imported markdown page should have a validator and a plain-text extractor");
  Require(markdown->file_exchange.export_extension.empty() &&
              markdown->file_exchange.import_extensions.empty(),
          "an imported markdown page should have no file form");
  Require(markdown->property_catalog.size() == 6 &&
              markdown->property_catalog.front().name == "Source system",
          "an imported markdown page should declare its six provenance properties");

  for (const auto& [kind, display_name] :
       {std::pair{document::DocumentKind::kCalendarEvent, "Calendar event"},
        {document::DocumentKind::kClientProfile, "Client"},
        {document::DocumentKind::kColleagueProfile, "Colleague"},
        {document::DocumentKind::kColleagueGroup, "Colleague group"}}) {
    const auto* descriptor = registry.Find(kind);
    Require(descriptor != nullptr && descriptor->display_name == display_name,
            "each calendar domain kind should be registered with its display name");
    Require(!descriptor->user_creatable, "calendar domain documents are created by the plugin");
    Require(descriptor->validator != nullptr && descriptor->plain_text != nullptr,
            "each calendar domain kind needs a validator and a plain-text extractor");
    Require(descriptor->file_exchange.export_extension.empty() &&
                descriptor->file_exchange.import_extensions.empty(),
            "calendar domain kinds have no file form");
  }
}

void TestBuiltInTemplatesAndValidatorsMatchTheirKinds() {
  const auto& registry = document::DocumentKindRegistry::Default();

  const auto* wiki = registry.Find(document::DocumentKind::kWikiPage);
  const auto empty_wiki = wiki->make_empty_snapshot("page-1", "Title");
  Require(QJsonDocument::fromJson(empty_wiki).object().value("blocks").isArray(),
          "a new wiki page should start as a BlockNote document");
  Require(empty_wiki == document::MakeBlockNoteSnapshotJson("page-1", "Title", QJsonArray{}),
          "the wiki page template should be the shared BlockNote snapshot JSON");

  const auto* notebook = registry.Find(document::DocumentKind::kJupyterNotebook);
  const auto notebook_object =
      QJsonDocument::fromJson(notebook->make_empty_snapshot("x", "y")).object();
  Require(
      notebook_object.value("cells").isArray() && notebook_object.value("nbformat").toInt() == 4,
      "a new notebook should start as an empty nbformat v4 document");

  const auto* board = registry.Find(document::DocumentKind::kProjectBoard);
  const auto board_object = QJsonDocument::fromJson(board->make_empty_snapshot("x", "y")).object();
  Require(
      board_object.value("tasks").isArray() && board_object.value("columns").toArray().size() == 3,
      "a new project board should start with three Kanban columns and no tasks");

  const auto* meeting = registry.Find(document::DocumentKind::kMeeting);
  const auto meeting_snapshot = meeting->make_empty_snapshot("meeting-1", "Weekly");
  Require(!meeting->validator(meeting_snapshot).error,
          "the meeting template should pass the meeting validator");
  Require(meeting->plain_text(meeting_snapshot).find("Weekly") != std::string::npos,
          "the meeting plain-text extractor should include the title");
}

// --- Resolving keys ---

void TestUnknownKeysFallBackToTheWikiPageAndAreLoggedOnce() {
  document::DocumentKindRegistry registry;
  document::RegisterBuiltInDocumentKinds(registry);

  LogCapture capture;
  for (int attempt = 0; attempt < 3; ++attempt) {
    Require(registry.FromKey(kUnknownKey) == document::DocumentKind::kWikiPage,
            "an unknown key should resolve to the wiki page");
    Require(registry.FromKey("") == document::DocumentKind::kWikiPage,
            "a missing key should resolve to the wiki page");
  }
  Require(registry.FromKey("jupyterNotebook") == document::DocumentKind::kJupyterNotebook,
          "a known key should still resolve to its own kind");

  const auto fallbacks = capture.Count("Unknown document kind");
  Require(fallbacks == 2,
          "the fallback should be logged once per unknown key, not once per document");
  Require(capture.Count("Unknown document kind '" + kUnknownKey + "'") == 1,
          "the log line should name the unknown key");

  LogCapture second_capture;
  static_cast<void>(registry.FromKey(kUnknownKey));
  Require(second_capture.Count("Unknown document kind") == 0,
          "a key already reported should not be logged again");
}

void TestUnregisteredKindIsHandledAsTheWikiPage() {
  document::DocumentKindRegistry registry;
  document::RegisterBuiltInDocumentKinds(registry);
  // A kind another registry knows: for `registry` it is not registered.
  document::DocumentKindRegistry other_registry;
  const ScopedKind meeting(other_registry, MakeMeetingDescriptor());

  Require(registry.Find(meeting.kind()) == nullptr,
          "a kind only another registry registered should not be found");
  Require(
      registry.DescriptorFor(meeting.kind()) == registry.Find(document::DocumentKind::kWikiPage),
      "an unregistered kind should be handled with the wiki page descriptor");

  // Only reachable through a registry without the default kind: nothing to fall back to.
  LogCapture capture;
  document::DocumentKindRegistry empty_registry;
  Require(empty_registry.DescriptorFor(document::DocumentKind::kTask) == nullptr,
          "without the default kind there is no descriptor to fall back to");
}

void TestUnregisteringAKindFallsBackForIt() {
  document::DocumentKindRegistry registry;
  document::RegisterBuiltInDocumentKinds(registry);
  const auto board = registry.FromKey("projectBoard");

  Require(registry.Unregister("projectBoard"), "unregistering a registered kind should succeed");
  Require(!registry.Unregister("projectBoard"),
          "unregistering twice should report the second miss");
  Require(registry.Find("projectBoard") == nullptr, "an unregistered kind should not be found");
  Require(registry.DescriptorFor(board) == registry.Find(document::DocumentKind::kWikiPage),
          "documents of an unregistered kind should be handled as wiki pages");
  // The value outlives its registration: it still names the kind, and re-registering revives it.
  Require(board.key() == "projectBoard", "a kind value should stay valid after unregistering");
}

// --- Registering ---

void TestRegisterRejectsIncompleteAndDuplicateDescriptors() {
  document::DocumentKindRegistry registry;

  auto valid = MakeImportableDescriptor(kRecipeKey, 0);
  auto missing_validator = MakeImportableDescriptor(kChecklistKey, 0);
  missing_validator.validator = nullptr;
  auto missing_template = MakeImportableDescriptor(kChecklistKey, 0);
  missing_template.make_empty_snapshot = nullptr;

  Require(registry.Register(MakeImportableDescriptor("", 0)) ==
              document::DocumentKindRegistrationError::kEmptyKey,
          "an empty key should be rejected");
  Require(registry.Register(std::move(missing_validator)) ==
              document::DocumentKindRegistrationError::kMissingValidator,
          "a kind without a validator should be rejected");
  Require(registry.Register(std::move(missing_template)) ==
              document::DocumentKindRegistrationError::kMissingEmptySnapshot,
          "a kind without an empty snapshot should be rejected");
  Require(registry.All().empty(), "rejected kinds should not be registered");

  Require(!registry.Register(std::move(valid)), "a complete kind should register");
  Require(registry.Register(MakeImportableDescriptor(kRecipeKey, 0)) ==
              document::DocumentKindRegistrationError::kDuplicateKey,
          "a second kind under the same key should be rejected");
  // Both earlier checklist attempts were rejected, so nothing was left behind under that key.
  Require(!registry.Register(MakeImportableDescriptor(kChecklistKey, 0)),
          "a kind rejected while incomplete should still be free to register once complete");
  Require(registry.All().size() == 2, "only the accepted kinds should be registered");

  Require(
      document::ToString(document::DocumentKindRegistrationError::kDuplicateKey) == "duplicate_key",
      "registration errors should have stable names");
}

void TestAllListsKindsInRegistrationOrder() {
  document::DocumentKindRegistry registry;
  const ScopedKind recipe(registry, MakeImportableDescriptor(kRecipeKey, 0));
  document::RegisterBuiltInDocumentKinds(registry);
  const ScopedKind checklist(registry, MakeImportableDescriptor(kChecklistKey, 0));

  const auto keys = std::vector<std::string_view>{"recipe",
                                                  "wikiPage",
                                                  "jupyterNotebook",
                                                  "excalidrawCanvas",
                                                  "openApiSpec",
                                                  "projectBoard",
                                                  "task",
                                                  "meeting",
                                                  "markdownPage",
                                                  "calendarEvent",
                                                  "clientProfile",
                                                  "colleagueProfile",
                                                  "colleagueGroup",
                                                  "checklist"};
  const auto kinds = registry.All();
  Require(kinds.size() == keys.size(), "All() should list every registered kind");
  for (std::size_t index = 0; index < keys.size(); ++index) {
    Require(kinds[index]->key == keys[index], "All() should keep registration order");
  }
}

void TestImportablePutsContentSniffersBeforeFileExtensions() {
  document::DocumentKindRegistry registry;
  document::RegisterBuiltInDocumentKinds(registry);
  const ScopedKind late_sniffer(registry, MakeImportableDescriptor(kChecklistKey, 35));
  const ScopedKind first_sniffer(registry, MakeImportableDescriptor(kRecipeKey, 5));

  const auto keys = std::vector<std::string_view>{
      "recipe", "jupyterNotebook", "excalidrawCanvas", "openApiSpec", "checklist", "projectBoard",
      // Last, because it is recognised by file extension alone.
      "wikiPage"};
  const auto kinds = registry.Importable();
  Require(kinds.size() == keys.size(), "Importable() should skip kinds without a file form");
  for (std::size_t index = 0; index < keys.size(); ++index) {
    Require(kinds[index]->key == keys[index],
            "Importable() should order sniffers by sniff_order and end with extension-only kinds");
  }
}

void TestAttachEditorFactory() {
  document::DocumentKindRegistry registry;
  document::RegisterBuiltInDocumentKinds(registry);
  Require(registry.Unregister("openApiSpec"), "the test needs a kind that is not registered");

  const auto* before = registry.Find(document::DocumentKind::kProjectBoard);
  int creations = 0;
  const auto factory = [&creations](QWidget*) -> std::unique_ptr<document::DocumentKindEditor> {
    ++creations;
    return nullptr;
  };

  Require(!registry.AttachEditorFactory(document::DocumentKind::kOpenApiSpec, factory),
          "attaching an editor to an unregistered kind should fail");
  Require(registry.AttachEditorFactory(document::DocumentKind::kProjectBoard, factory),
          "attaching an editor to a kind without one should succeed");
  Require(!registry.AttachEditorFactory(document::DocumentKind::kProjectBoard, factory),
          "attaching a second editor should fail");
  Require(registry.Find(document::DocumentKind::kProjectBoard)->editor_factory != nullptr,
          "the kind should now have an editor factory");
  Require(!before->editor_factory, "a descriptor pointer handed out earlier should stay unchanged");

  Require(!registry.Find(document::DocumentKind::kWikiPage)->editor_factory,
          "other kinds should be left alone");
  Require(creations == 0, "attaching a factory should not create an editor");
}

void TestRegistryToleratesConcurrentLookups() {
  const auto& registry = document::DocumentKindRegistry::Default();
  std::atomic<int> mismatches = 0;

  std::vector<std::thread> readers;
  for (int reader = 0; reader < 4; ++reader) {
    readers.emplace_back([&registry, &mismatches]() {
      for (int attempt = 0; attempt < 2000; ++attempt) {
        const auto kind = registry.FromKey("jupyterNotebook");
        const auto* descriptor = registry.Find(kind);
        if (descriptor == nullptr || descriptor->key != "jupyterNotebook" ||
            registry.DescriptorFor(kind) != descriptor) {
          ++mismatches;
        }
      }
    });
  }
  for (auto& reader : readers) {
    reader.join();
  }
  Require(mismatches == 0, "lookups from several threads should all resolve the same descriptor");
}

// --- A kind that only this test knows ---

void TestAKindRegisteredByTheTestIsValidatedThroughTheRegistry() {
  const ScopedKind meeting(document::DocumentKindRegistry::Default(), MakeMeetingDescriptor());

  const auto valid = document::DocumentValidator::ParseAndValidateSnapshot(
      QByteArray(R"({"id":"m1","title":"Weekly","phrases":[]})"), meeting.kind());
  Require(!valid.error, "the registered validator should accept the kind's own content");
  Require(valid.raw_snapshot_json == R"({"id":"m1","title":"Weekly","phrases":[]})",
          "the registered validator should return the raw snapshot");

  const auto invalid = document::DocumentValidator::ParseAndValidateSnapshot(
      QByteArray(R"([{"type":"paragraph"}])"), meeting.kind());
  Require(invalid.error.has_value() &&
              invalid.error->message.find("meeting record") != std::string::npos,
          "the registered validator should reject content of another shape, in its own words");

  // The built-in strategies stay available to every kind.
  const auto* notebook =
      document::DocumentKindRegistry::Default().Find(document::DocumentKind::kJupyterNotebook);
  const auto as_notebook = notebook->validator(QByteArray(R"({"cells":[],"nbformat":4})"));
  Require(!as_notebook.error && !as_notebook.document.has_value(),
          "a built-in kind should still validate with its own strategy");

  const auto* descriptor = document::DocumentKindRegistry::Default().Find(meeting.kind());
  Require(descriptor->make_empty_snapshot("m2", "Weekly") ==
              QByteArray(R"({"id":"m2","title":"","phrases":[]})"),
          "the kind's own empty-document template should be used");
}

void TestRegisteringBuiltInKindsTwiceIsHarmless() {
  document::DocumentKindRegistry registry;
  document::RegisterBuiltInDocumentKinds(registry);
  document::RegisterBuiltInDocumentKinds(registry);
  Require(registry.All().size() == 12,
          "registering the built-in kinds twice should not duplicate them");
}

}  // namespace

int main() {
  TestDefaultKindIsTheWikiPage();
  TestBuiltInKeysAreUnchanged();
  TestDefaultRegistryHoldsTheBuiltInKindsInOrder();
  TestBuiltInDescriptorsDescribeTheKindsAsHandledBefore();
  TestBuiltInTemplatesAndValidatorsMatchTheirKinds();
  TestUnknownKeysFallBackToTheWikiPageAndAreLoggedOnce();
  TestUnregisteredKindIsHandledAsTheWikiPage();
  TestUnregisteringAKindFallsBackForIt();
  TestRegisterRejectsIncompleteAndDuplicateDescriptors();
  TestAllListsKindsInRegistrationOrder();
  TestImportablePutsContentSniffersBeforeFileExtensions();
  TestAttachEditorFactory();
  TestRegistryToleratesConcurrentLookups();
  TestAKindRegisteredByTheTestIsValidatedThroughTheRegistry();
  TestRegisteringBuiltInKindsTwiceIsHarmless();

  spdlog::info("cppwiki_document_kind_registry_tests passed");
  return EXIT_SUCCESS;
}
