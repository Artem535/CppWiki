#ifndef CPPWIKI_SRC_GUI_DOCUMENT_FILE_EXCHANGE_H_
#define CPPWIKI_SRC_GUI_DOCUMENT_FILE_EXCHANGE_H_

#include <QString>
#include <optional>

#include "document/document_kind.h"

namespace cppwiki::gui::document_file_exchange {

// Native file dialog name filter for exporting a document of the given kind (issue #96) — the
// same filter the kind's files are imported with, matching the filters the removed in-page
// FileActionsToolbar (NotebookView.tsx) and inline Excalidraw import/export buttons used. Both
// come from the kind's descriptor; empty for a kind without a file form, which has no import/
// export concept at all.
auto FileDialogNameFilterForKind(document::DocumentKind kind) -> QString;

// Suggested export file extension (without the leading dot) for the given kind. Empty for a kind
// without a file form, which is also what hides the Export action for it.
auto FileExtensionForKind(document::DocumentKind kind) -> QString;

// Native file dialog name filter covering every importable file type (issue #102 follow-up:
// import is no longer scoped to the currently open document's kind), used to pick the source
// file for Page::ImportDocumentAsNewFile(). Built from the registered kinds.
auto ImportAnyKindNameFilter() -> QString;

// Determines which registered document kind an imported file holds, asking the kinds in the
// order Import tries them (DocumentKindRegistry::Importable()). Content shape wins: a kind that
// recognises the file's JSON claims it whatever the file is called — valid nbformat
// (a "cells" array and numeric "nbformat") -> kJupyterNotebook, an Excalidraw scene
// ("elements"/"appState"/"files") -> kExcalidrawCanvas, OpenAPI/Swagger (a top-level "openapi"
// or "swagger" string) -> kOpenApiSpec, a board ("tasks" and "columns" arrays) -> kProjectBoard.
// Only when none does is the file name consulted: a .md/.markdown file then becomes a kWikiPage,
// whose content is Markdown text rather than this kind's native JSON block format — see
// QEditorBridge::StashPendingMarkdownImport(). std::nullopt if no kind claims the file.
auto DetectImportableDocumentKind(const QString& file_name, const QString& content)
    -> std::optional<document::DocumentKind>;

}  // namespace cppwiki::gui::document_file_exchange

#endif  // CPPWIKI_SRC_GUI_DOCUMENT_FILE_EXCHANGE_H_
