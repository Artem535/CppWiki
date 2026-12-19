#ifndef CPPWIKI_SRC_GUI_DOCUMENT_KIND_EDITORS_H_
#define CPPWIKI_SRC_GUI_DOCUMENT_KIND_EDITORS_H_

#include "document/document_kind_registry.h"

namespace cppwiki::gui {

// Gives the built-in document kinds their native editors by attaching an editor factory to each
// kind in `registry` that has one: the project board, rendered by ProjectBoardNativeWidget, and
// the read-only MeetingRecordEditor and MarkdownPageViewer. The built-in kinds must already be
// registered; those without a native editor keep the web editor. Calling it again changes nothing.
void RegisterBuiltInDocumentKindEditors(
    document::DocumentKindRegistry& registry = document::DocumentKindRegistry::Default());

}  // namespace cppwiki::gui

#endif  // CPPWIKI_SRC_GUI_DOCUMENT_KIND_EDITORS_H_
