#ifndef CPPWIKI_SRC_GUI_MARKDOWN_MARKDOWN_PAGE_VIEWER_H_
#define CPPWIKI_SRC_GUI_MARKDOWN_MARKDOWN_PAGE_VIEWER_H_

#include <QByteArray>
#include <functional>

#include "document/document_kind_editor.h"

class QLabel;
class QTextBrowser;
class QWidget;

namespace cppwiki::gui {

// Read-only native view of an imported Markdown page. Connectors own the content and
// provenance; this view only renders the stored snapshot (including source collection/URL/
// revision) and never reports an edit.
class MarkdownPageViewer final : public document::DocumentKindEditor {
 public:
  explicit MarkdownPageViewer(QWidget* parent = nullptr);
  ~MarkdownPageViewer() override;

  [[nodiscard]] auto Widget() const -> QWidget* override;
  void Load(const QByteArray& raw_snapshot_json) override;
  [[nodiscard]] auto Snapshot() const -> QByteArray override;
  void SetEditedHandler(std::function<void()> handler) override;

 private:
  QWidget* widget_ = nullptr;
  QLabel* title_label_ = nullptr;
  QLabel* metadata_label_ = nullptr;
  QTextBrowser* body_view_ = nullptr;
  QByteArray raw_snapshot_json_;
  std::function<void()> edited_handler_;
};

}  // namespace cppwiki::gui

#endif  // CPPWIKI_SRC_GUI_MARKDOWN_MARKDOWN_PAGE_VIEWER_H_
