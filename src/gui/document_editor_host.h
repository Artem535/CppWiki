#ifndef CPPWIKI_SRC_GUI_DOCUMENT_EDITOR_HOST_H_
#define CPPWIKI_SRC_GUI_DOCUMENT_EDITOR_HOST_H_

#include <QByteArray>
#include <QWidget>
#include <map>
#include <memory>
#include <string>

#include "document/document_kind.h"

class QStackedWidget;

namespace cppwiki::document {
class DocumentKindEditor;
}

namespace cppwiki::gui {

// The editor area of a page. It shows either the web editor, the fallback for every kind whose
// descriptor has no editor factory, or the native editor of the kind's descriptor, which is
// created the first time that kind is shown and reused from then on. Saving, the editability gate
// and conflict handling stay with Page; the host only decides which editor is on screen and
// carries content to and from it.
class DocumentEditorHost final : public QWidget {
  Q_OBJECT

 public:
  // `web_editor` becomes a child of the host and the editor shown initially.
  explicit DocumentEditorHost(QWidget* web_editor, QWidget* parent = nullptr);
  ~DocumentEditorHost() override;

  DocumentEditorHost(const DocumentEditorHost&) = delete;
  auto operator=(const DocumentEditorHost&) -> DocumentEditorHost& = delete;

  // Shows the editor of `kind`: its native editor, or the web editor when the kind has none.
  // Returns that native editor, or nullptr for the web editor.
  [[nodiscard]] auto Show(const document::DocumentKind& kind) -> document::DocumentKindEditor*;

  // The native editor created for `kind` so far, or nullptr when the kind has none or was never
  // shown.
  [[nodiscard]] auto NativeEditor(const document::DocumentKind& kind) const
      -> document::DocumentKindEditor*;

  // True while the web editor is the one on screen (the fallback for kinds without a native
  // editor). Used by actions that only make sense for web-editor content, such as PDF export.
  [[nodiscard]] auto IsShowingWebEditor() const -> bool;

 signals:
  // The user edited the document in the native editor of `kind`.
  void documentEdited(cppwiki::document::DocumentKind kind);

 private:
  struct NativeEditorSlot {
    std::unique_ptr<document::DocumentKindEditor> editor;
  };

  [[nodiscard]] auto CreateNativeEditor(const document::DocumentKind& kind)
      -> document::DocumentKindEditor*;

  QStackedWidget* stack_ = nullptr;
  QWidget* web_editor_ = nullptr;
  // Keyed by kind key, so a kind has at most one editor whatever order it is shown in.
  std::map<std::string, NativeEditorSlot> native_editors_;
};

}  // namespace cppwiki::gui

#endif  // CPPWIKI_SRC_GUI_DOCUMENT_EDITOR_HOST_H_
