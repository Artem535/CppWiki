#ifndef CPPWIKI_SRC_GUI_MEETING_MEETING_RECORD_EDITOR_H_
#define CPPWIKI_SRC_GUI_MEETING_MEETING_RECORD_EDITOR_H_

#include <QByteArray>
#include <functional>

#include "document/document_kind_editor.h"

class QLabel;
class QTextBrowser;
class QWidget;

namespace cppwiki::gui {

// Read-only native view of a meeting record: metadata, an optional summary and a transcript
// browser. The call service writes the record and the summary plugin attaches a completed
// summary; this editor displays the stored snapshot (including the stable evidence ids) and never
// reports an edit.
class MeetingRecordEditor final : public document::DocumentKindEditor {
 public:
  explicit MeetingRecordEditor(QWidget* parent = nullptr);
  ~MeetingRecordEditor() override;

  [[nodiscard]] auto Widget() const -> QWidget* override;
  void Load(const QByteArray& raw_snapshot_json) override;
  [[nodiscard]] auto Snapshot() const -> QByteArray override;
  void SetEditedHandler(std::function<void()> handler) override;

 private:
  QWidget* widget_ = nullptr;
  QLabel* title_label_ = nullptr;
  QLabel* metadata_label_ = nullptr;
  QTextBrowser* summary_view_ = nullptr;
  QTextBrowser* transcript_view_ = nullptr;
  QByteArray raw_snapshot_json_;
  std::function<void()> edited_handler_;
};

}  // namespace cppwiki::gui

#endif  // CPPWIKI_SRC_GUI_MEETING_MEETING_RECORD_EDITOR_H_
