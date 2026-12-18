#ifndef CPPWIKI_SRC_DOCUMENT_DOCUMENT_KIND_EDITOR_H_
#define CPPWIKI_SRC_DOCUMENT_DOCUMENT_KIND_EDITOR_H_

#include <QByteArray>
#include <functional>
#include <memory>

class QWidget;

namespace cppwiki::document {

// A native editor for one document kind, created by the kind's editor factory. The host owns the
// tab, saving, the editability gate and conflict handling; the editor only renders its kind's raw
// snapshot JSON and reports edits through the handler the host installs.
class DocumentKindEditor {
 public:
  virtual ~DocumentKindEditor() = default;

  // The widget the host parents into its editor area. Stays valid for the editor's lifetime.
  [[nodiscard]] virtual auto Widget() const -> QWidget* = 0;

  // Replaces the displayed content with `raw_snapshot_json`, exactly as the repository stores it.
  virtual void Load(const QByteArray& raw_snapshot_json) = 0;

  // The current content, in the shape Load() accepts.
  [[nodiscard]] virtual auto Snapshot() const -> QByteArray = 0;

  // Installs the host's edit notification. The editor calls `handler` after every user edit.
  virtual void SetEditedHandler(std::function<void()> handler) = 0;
};

using DocumentKindEditorFactory =
    std::function<std::unique_ptr<DocumentKindEditor>(QWidget* parent)>;

}  // namespace cppwiki::document

#endif  // CPPWIKI_SRC_DOCUMENT_DOCUMENT_KIND_EDITOR_H_
