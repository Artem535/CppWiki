#include <spdlog/spdlog.h>

#include <QJsonArray>
#include <QJsonObject>
#include <string>
#include <utility>
#include <vector>

#include "core/qt_string.h"
#include "document/block_note_snapshot.h"
#include "document/calendar_entities_schema.h"
#include "document/document_kind_registry.h"
#include "document/document_plain_text.h"
#include "document/markdown_page_schema.h"
#include "document/meeting_document_schema.h"

namespace cppwiki::document {
namespace {

// Seed content of a new wiki page or task: a BlockNote document with no blocks, carrying the
// owning page's id and title.
auto MakeEmptyBlockNoteSnapshot(std::string_view document_id, std::string_view title)
    -> QByteArray {
  return MakeBlockNoteSnapshotJson(document_id, title, QJsonArray{});
}

// Minimal, valid nbformat v4 document with no cells — the seed content for a newly created
// jupyterNotebook document. Deliberately not a full nbformat schema (validation of that shape is
// out of scope per #52); just enough for NotebookView.tsx to render an empty notebook.
auto MakeEmptyNotebookSnapshot() -> QByteArray {
  QJsonObject notebook;
  notebook.insert(QStringLiteral("cells"), QJsonArray{});
  notebook.insert(QStringLiteral("metadata"), QJsonObject{});
  notebook.insert(QStringLiteral("nbformat"), 4);
  notebook.insert(QStringLiteral("nbformat_minor"), 5);
  return QJsonDocument(notebook).toJson(QJsonDocument::Compact);
}

// Minimal, valid Excalidraw scene with no elements — the seed content for a newly created
// excalidrawCanvas document. Shape must match ExcalidrawSceneJson (frontend/editor/src/canvas/
// excalidrawScene.ts): {type: "excalidraw", version: 2, elements: [], appState: {...}, files: {}}.
auto MakeEmptyExcalidrawSceneSnapshot() -> QByteArray {
  QJsonObject scene;
  scene.insert(QStringLiteral("type"), QStringLiteral("excalidraw"));
  scene.insert(QStringLiteral("version"), 2);
  scene.insert(QStringLiteral("elements"), QJsonArray{});
  scene.insert(QStringLiteral("appState"), QJsonObject{});
  scene.insert(QStringLiteral("files"), QJsonObject{});
  return QJsonDocument(scene).toJson(QJsonDocument::Compact);
}

// Minimal, valid OpenAPI 3.0 document with no paths — the seed content for a newly created
// openApiSpec document (issue #107). JSON only for v1 (no YAML support); the shape just needs to
// be well-formed JSON with the fields swagger-ui-react (frontend/editor/src/openapi/
// OpenApiSpecView.tsx) expects to render an empty spec.
auto MakeEmptyOpenApiSpecSnapshot() -> QByteArray {
  QJsonObject info;
  info.insert(QStringLiteral("title"), QStringLiteral("New API"));
  info.insert(QStringLiteral("version"), QStringLiteral("1.0.0"));

  QJsonObject spec;
  spec.insert(QStringLiteral("openapi"), QStringLiteral("3.0.0"));
  spec.insert(QStringLiteral("info"), info);
  spec.insert(QStringLiteral("paths"), QJsonObject{});
  return QJsonDocument(spec).toJson(QJsonDocument::Compact);
}

// Minimal seed content for a newly created projectBoard document: an empty task list plus a
// default set of Kanban columns, matching the shared task/column schema frontend/editor/src/
// project/ProjectBoardView.tsx's Gantt/Kanban/DataGrid views all read from.
auto MakeEmptyProjectBoardSnapshot() -> QByteArray {
  QJsonObject board;
  board.insert(QStringLiteral("tasks"), QJsonArray{});
  QJsonArray columns;
  for (const auto& [id, label] :
       {std::pair{"todo", "To do"}, std::pair{"inProgress", "In progress"},
        std::pair{"done", "Done"}}) {
    QJsonObject column;
    column.insert(QStringLiteral("id"), QString::fromLatin1(id));
    column.insert(QStringLiteral("label"), QString::fromLatin1(label));
    columns.append(column);
  }
  board.insert(QStringLiteral("columns"), columns);
  return QJsonDocument(board).toJson(QJsonDocument::Compact);
}

// Content shapes Import recognises. Each returns false for anything but a JSON object, so callers
// need no separate check.

auto LooksLikeNotebook(const QJsonDocument& content) -> bool {
  const auto object = content.object();
  return object.value(QStringLiteral("cells")).isArray() &&
         object.value(QStringLiteral("nbformat")).isDouble();
}

auto LooksLikeExcalidrawScene(const QJsonDocument& content) -> bool {
  const auto object = content.object();
  return object.value(QStringLiteral("elements")).isArray() &&
         object.value(QStringLiteral("appState")).isObject() &&
         object.value(QStringLiteral("files")).isObject();
}

auto LooksLikeOpenApiSpec(const QJsonDocument& content) -> bool {
  const auto object = content.object();
  return object.value(QStringLiteral("openapi")).isString() ||
         object.value(QStringLiteral("swagger")).isString();
}

auto LooksLikeProjectBoard(const QJsonDocument& content) -> bool {
  const auto object = content.object();
  return object.value(QStringLiteral("tasks")).isArray() &&
         object.value(QStringLiteral("columns")).isArray();
}

// Property catalog entries. "Status" is a select whose vocabulary belongs to the kind, which is
// why each kind passes its own options; "Owner" is shared as-is.

auto StatusPropertySpec(std::vector<std::string> options, std::string default_value)
    -> DocumentKindPropertySpec {
  return DocumentKindPropertySpec{
      .name = "Status",
      .value_kind = knowledge::PropertyValueKind::kSelect,
      .options = std::move(options),
      .default_values = {std::move(default_value)},
  };
}

auto OwnerPropertySpec() -> DocumentKindPropertySpec {
  return DocumentKindPropertySpec{
      .name = "Owner",
      .value_kind = knowledge::PropertyValueKind::kText,
      .options = {},
      .default_values = {},
      .defaults_to_creator = true,
  };
}

// Each function describes one built-in kind exactly as the host handled it when kinds were an
// enum: a change here is a behaviour change for that kind, not a refactor.

auto MakeWikiPageDescriptor() -> DocumentKindDescriptor {
  return DocumentKindDescriptor{
      .key = std::string(kWikiPageKey),
      .display_name = "Wiki page",
      .user_creatable = true,
      .validator = &DocumentValidator::ValidateBlockNoteSnapshot,
      .payload = DocumentKindPayload::kBlockArray,
      .make_empty_snapshot = &MakeEmptyBlockNoteSnapshot,
      .file_exchange =
          DocumentKindFileExchange{
              // A wiki page has no file form of its own, so it is never exported. Import does
              // accept Markdown, which only the web editor can turn into blocks.
              .export_extension = "",
              .import_extensions = {"md", "markdown"},
              .dialog_name_filter = "Markdown (*.md *.markdown)",
              // Known by extension alone, which is why Import tries it after every sniffer.
              .sniff_content = nullptr,
              .sniff_order = 0,
              .import_handling = ImportContentHandling::kEditorParsesText,
          },
      .icon_resource_path = ":/cppwiki/icons/document-wiki-page.svg",
      .property_catalog = {StatusPropertySpec({"Draft", "Published"}, "Draft"),
                           OwnerPropertySpec()},
      .editor_factory = nullptr,
      .plain_text = &BlockNotePlainTextFromSnapshot,
  };
}

auto MakeJupyterNotebookDescriptor() -> DocumentKindDescriptor {
  return DocumentKindDescriptor{
      .key = std::string(kJupyterNotebookKey),
      .display_name = "Jupyter notebook",
      .user_creatable = true,
      .validator = &DocumentValidator::ValidateWellFormedJsonSnapshot,
      .payload = DocumentKindPayload::kRawJson,
      .make_empty_snapshot = [](std::string_view,
                                std::string_view) { return MakeEmptyNotebookSnapshot(); },
      .file_exchange =
          DocumentKindFileExchange{
              .export_extension = "ipynb",
              .import_extensions = {"ipynb"},
              .dialog_name_filter = "Jupyter Notebook (*.ipynb)",
              .sniff_content = &LooksLikeNotebook,
              .sniff_order = 10,
              .import_handling = ImportContentHandling::kStoreRawText,
          },
      .icon_resource_path = ":/cppwiki/icons/document-jupyter-notebook.svg",
      .property_catalog = {StatusPropertySpec({"Draft", "Reviewed"}, "Draft"), OwnerPropertySpec()},
      .editor_factory = nullptr,
      .plain_text = &JsonPlainTextFromSnapshot,
  };
}

auto MakeExcalidrawCanvasDescriptor() -> DocumentKindDescriptor {
  return DocumentKindDescriptor{
      .key = std::string(kExcalidrawCanvasKey),
      .display_name = "Excalidraw canvas",
      .user_creatable = true,
      .validator = &DocumentValidator::ValidateWellFormedJsonSnapshot,
      .payload = DocumentKindPayload::kRawJson,
      .make_empty_snapshot = [](std::string_view,
                                std::string_view) { return MakeEmptyExcalidrawSceneSnapshot(); },
      .file_exchange =
          DocumentKindFileExchange{
              .export_extension = "excalidraw",
              .import_extensions = {"excalidraw"},
              .dialog_name_filter = "Excalidraw scene (*.excalidraw)",
              .sniff_content = &LooksLikeExcalidrawScene,
              .sniff_order = 20,
              .import_handling = ImportContentHandling::kStoreRawText,
          },
      .icon_resource_path = ":/cppwiki/icons/document-excalidraw-canvas.svg",
      .property_catalog = {StatusPropertySpec({"Draft", "Final"}, "Draft"), OwnerPropertySpec()},
      .editor_factory = nullptr,
      .plain_text = &JsonPlainTextFromSnapshot,
  };
}

auto MakeOpenApiSpecDescriptor() -> DocumentKindDescriptor {
  return DocumentKindDescriptor{
      .key = std::string(kOpenApiSpecKey),
      .display_name = "OpenAPI spec",
      .user_creatable = true,
      .validator = &DocumentValidator::ValidateWellFormedJsonSnapshot,
      .payload = DocumentKindPayload::kRawJson,
      .make_empty_snapshot = [](std::string_view,
                                std::string_view) { return MakeEmptyOpenApiSpecSnapshot(); },
      .file_exchange =
          DocumentKindFileExchange{
              .export_extension = "json",
              .import_extensions = {"json"},
              .dialog_name_filter = "OpenAPI spec (*.json)",
              .sniff_content = &LooksLikeOpenApiSpec,
              .sniff_order = 30,
              .import_handling = ImportContentHandling::kStoreRawText,
          },
      .icon_resource_path = ":/cppwiki/icons/document-openapi-spec.svg",
      .property_catalog = {StatusPropertySpec({"Draft", "Stable", "Deprecated"}, "Draft"),
                           OwnerPropertySpec()},
      .editor_factory = nullptr,
      .plain_text = &JsonPlainTextFromSnapshot,
  };
}

// Project board (ADR-017 follow-up): a shared task list rendered through switchable
// Gantt/Kanban/DataGrid views (SVAR's open-source React components), all reading/writing the
// same underlying tasks array — see frontend/editor/src/project/ProjectBoardView.tsx.
auto MakeProjectBoardDescriptor() -> DocumentKindDescriptor {
  return DocumentKindDescriptor{
      .key = std::string(kProjectBoardKey),
      .display_name = "Project board",
      .user_creatable = true,
      .validator = &DocumentValidator::ValidateWellFormedJsonSnapshot,
      .payload = DocumentKindPayload::kRawJson,
      .make_empty_snapshot = [](std::string_view,
                                std::string_view) { return MakeEmptyProjectBoardSnapshot(); },
      .file_exchange =
          DocumentKindFileExchange{
              .export_extension = "json",
              .import_extensions = {"json"},
              .dialog_name_filter = "Project board (*.json)",
              .sniff_content = &LooksLikeProjectBoard,
              .sniff_order = 40,
              .import_handling = ImportContentHandling::kStoreRawText,
          },
      .icon_resource_path = ":/cppwiki/icons/document-project-board.svg",
      .property_catalog = {StatusPropertySpec({"Not started", "In progress", "Done"},
                                              "Not started"),
                           OwnerPropertySpec()},
      // The project board's native editor lives with the widget, in the GUI layer, which
      // attaches it at startup (gui::RegisterBuiltInDocumentKindEditors).
      .editor_factory = nullptr,
      .plain_text = &JsonPlainTextFromSnapshot,
  };
}

// A task is created by workflows, never by hand from the "New document" menu, and has no file
// form or dedicated icon: it is shown with the wiki page icon. Its content is BlockNote JSON and
// is validated as such, but still travels to the editor as raw JSON.
auto MakeTaskDescriptor() -> DocumentKindDescriptor {
  return DocumentKindDescriptor{
      .key = std::string(kTaskKey),
      .display_name = "Task",
      .user_creatable = false,
      .validator = &DocumentValidator::ValidateBlockNoteSnapshot,
      .payload = DocumentKindPayload::kRawJson,
      .make_empty_snapshot = &MakeEmptyBlockNoteSnapshot,
      .file_exchange = DocumentKindFileExchange{},
      .icon_resource_path = "",
      .property_catalog = {},
      .editor_factory = nullptr,
      .plain_text = &BlockNotePlainTextFromSnapshot,
  };
}

// A meeting record is created by the call service when a call starts, never from the "New
// document" menu. Its content is a structured JSON snapshot holding the transcript phrases with
// stable evidence ids; the typed properties mirror the metadata the UI and search need.
auto MakeMeetingDescriptor() -> DocumentKindDescriptor {
  return DocumentKindDescriptor{
      .key = std::string(kMeetingKey),
      .display_name = "Meeting record",
      .user_creatable = false,
      .validator = &ValidateMeetingSnapshotJson,
      .payload = DocumentKindPayload::kRawJson,
      .make_empty_snapshot = &MakeEmptyMeetingSnapshot,
      .file_exchange = DocumentKindFileExchange{},
      .icon_resource_path = "",
      .property_catalog =
          {
              DocumentKindPropertySpec{
                  .name = std::string(kMeetingParticipantsProperty),
                  .value_kind = knowledge::PropertyValueKind::kTags,
              },
              DocumentKindPropertySpec{
                  .name = std::string(kMeetingStartTimeProperty),
                  .value_kind = knowledge::PropertyValueKind::kDate,
              },
              DocumentKindPropertySpec{
                  .name = std::string(kMeetingEndTimeProperty),
                  .value_kind = knowledge::PropertyValueKind::kDate,
              },
              DocumentKindPropertySpec{
                  .name = std::string(kMeetingStateProperty),
                  .value_kind = knowledge::PropertyValueKind::kSelect,
                  .options = {"recording", "completed", "failed"},
                  .default_values = {"recording"},
              },
              DocumentKindPropertySpec{
                  .name = std::string(kMeetingSourceCallProperty),
                  .value_kind = knowledge::PropertyValueKind::kText,
              },
          },
      .editor_factory = nullptr,
      .plain_text = &MeetingPlainTextFromSnapshot,
  };
}

// Read-only imported Markdown pages (issue #252). Connectors such as Outline create them; they
// are never offered in the New document menu and have no file form. Source provenance lives in
// the snapshot and is shown by the native viewer.
auto MakeMarkdownPageDescriptor() -> DocumentKindDescriptor {
  return DocumentKindDescriptor{
      .key = std::string(kMarkdownPageKey),
      .display_name = "Markdown page",
      .user_creatable = false,
      .validator = &ValidateMarkdownPageSnapshotJson,
      .payload = DocumentKindPayload::kRawJson,
      .make_empty_snapshot = &MakeEmptyMarkdownPageSnapshot,
      .file_exchange = DocumentKindFileExchange{},
      .icon_resource_path = "",
      .property_catalog =
          {
              DocumentKindPropertySpec{.name = std::string(kMarkdownPageSourceSystemProperty)},
              DocumentKindPropertySpec{.name = std::string(kMarkdownPageSourceUrlProperty)},
              DocumentKindPropertySpec{.name = std::string(kMarkdownPageSourceCollectionProperty)},
              DocumentKindPropertySpec{.name = std::string(kMarkdownPageSourceDocumentProperty)},
              DocumentKindPropertySpec{.name = std::string(kMarkdownPageSourceRevisionProperty)},
              DocumentKindPropertySpec{.name = std::string(kMarkdownPageSourceUpdatedAtProperty)},
          },
      .editor_factory = nullptr,
      .plain_text = &MarkdownPagePlainTextFromSnapshot,
  };
}

// Calendar domain (issue #283). The event/contact documents are created by the calendar plugin
// and its native view; they are never offered in the New document menu.
auto MakeCalendarEventDescriptor() -> DocumentKindDescriptor {
  return DocumentKindDescriptor{
      .key = std::string(kCalendarEventKey),
      .display_name = "Calendar event",
      .user_creatable = false,
      .validator = &ValidateCalendarEventSnapshotJson,
      .payload = DocumentKindPayload::kRawJson,
      .make_empty_snapshot = &MakeEmptyCalendarEventSnapshot,
      .file_exchange = DocumentKindFileExchange{},
      .icon_resource_path = ":/cppwiki/icons/rail-calendar.svg",
      .property_catalog = {},
      .editor_factory = nullptr,
      .plain_text = &CalendarEventPlainTextFromSnapshot,
  };
}

auto MakeClientProfileDescriptor() -> DocumentKindDescriptor {
  return DocumentKindDescriptor{
      .key = std::string(kClientProfileKey),
      .display_name = "Client",
      .user_creatable = false,
      .validator = &ValidateClientProfileSnapshotJson,
      .payload = DocumentKindPayload::kRawJson,
      .make_empty_snapshot = &MakeEmptyClientProfileSnapshot,
      .file_exchange = DocumentKindFileExchange{},
      .icon_resource_path = "",
      .property_catalog = {},
      .editor_factory = nullptr,
      .plain_text = &ClientProfilePlainTextFromSnapshot,
  };
}

auto MakeColleagueProfileDescriptor() -> DocumentKindDescriptor {
  return DocumentKindDescriptor{
      .key = std::string(kColleagueProfileKey),
      .display_name = "Colleague",
      .user_creatable = false,
      .validator = &ValidateColleagueProfileSnapshotJson,
      .payload = DocumentKindPayload::kRawJson,
      .make_empty_snapshot = &MakeEmptyColleagueProfileSnapshot,
      .file_exchange = DocumentKindFileExchange{},
      .icon_resource_path = "",
      .property_catalog = {},
      .editor_factory = nullptr,
      .plain_text = &ColleagueProfilePlainTextFromSnapshot,
  };
}

auto MakeColleagueGroupDescriptor() -> DocumentKindDescriptor {
  return DocumentKindDescriptor{
      .key = std::string(kColleagueGroupKey),
      .display_name = "Colleague group",
      .user_creatable = false,
      .validator = &ValidateColleagueGroupSnapshotJson,
      .payload = DocumentKindPayload::kRawJson,
      .make_empty_snapshot = &MakeEmptyColleagueGroupSnapshot,
      .file_exchange = DocumentKindFileExchange{},
      .icon_resource_path = "",
      .property_catalog = {},
      .editor_factory = nullptr,
      .plain_text = &ColleagueGroupPlainTextFromSnapshot,
  };
}

}  // namespace

void RegisterBuiltInDocumentKinds(DocumentKindRegistry& registry) {
  auto descriptors = std::vector<DocumentKindDescriptor>{
      MakeWikiPageDescriptor(),         MakeJupyterNotebookDescriptor(),
      MakeExcalidrawCanvasDescriptor(), MakeOpenApiSpecDescriptor(),
      MakeProjectBoardDescriptor(),     MakeTaskDescriptor(),
      MakeMeetingDescriptor(),          MakeMarkdownPageDescriptor(),
      MakeCalendarEventDescriptor(),    MakeClientProfileDescriptor(),
      MakeColleagueProfileDescriptor(), MakeColleagueGroupDescriptor()};
  for (auto& descriptor : descriptors) {
    const auto key = descriptor.key;
    const auto error = registry.Register(std::move(descriptor));
    if (error == DocumentKindRegistrationError::kDuplicateKey) {
      continue;
    }
    if (error) {
      spdlog::error("Built-in document kind '{}' could not be registered: {}", key,
                    ToString(*error));
    }
  }
}

}  // namespace cppwiki::document
