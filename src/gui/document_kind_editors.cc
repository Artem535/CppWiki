#include "gui/document_kind_editors.h"

#include <QByteArray>
#include <QMetaObject>
#include <QPointer>
#include <QWidget>
#include <functional>
#include <memory>
#include <utility>

#include "document/document_kind_editor.h"
#include "gui/markdown/markdown_page_viewer.h"
#include "gui/meeting/meeting_record_editor.h"
#include "gui/project_board/project_board_native_widget.h"

namespace cppwiki::gui {
namespace {

// ProjectBoardNativeWidget behind the editor contract of the document kind registry.
class ProjectBoardEditor final : public document::DocumentKindEditor {
 public:
  explicit ProjectBoardEditor(QWidget* parent)
      : widget_(new project_board::ProjectBoardNativeWidget(parent)) {}

  [[nodiscard]] auto Widget() const -> QWidget* override {
    return widget_;
  }

  void Load(const QByteArray& raw_snapshot_json) override {
    widget_->LoadFromJson(raw_snapshot_json);
  }

  [[nodiscard]] auto Snapshot() const -> QByteArray override {
    return widget_->ToJson();
  }

  void SetEditedHandler(std::function<void()> handler) override {
    edited_connection_ =
        QObject::connect(widget_, &project_board::ProjectBoardNativeWidget::documentEdited, widget_,
                         [handler = std::move(handler)]() { handler(); });
  }

 private:
  QPointer<project_board::ProjectBoardNativeWidget> widget_;
  QMetaObject::Connection edited_connection_;
};

}  // namespace

void RegisterBuiltInDocumentKindEditors(document::DocumentKindRegistry& registry) {
  registry.AttachEditorFactory(
      document::DocumentKind::kProjectBoard,
      [](QWidget* parent) -> std::unique_ptr<document::DocumentKindEditor> {
        return std::make_unique<ProjectBoardEditor>(parent);
      });
  registry.AttachEditorFactory(
      document::DocumentKind::kMeeting,
      [](QWidget* parent) -> std::unique_ptr<document::DocumentKindEditor> {
        return std::make_unique<MeetingRecordEditor>(parent);
      });
  registry.AttachEditorFactory(
      document::DocumentKind::kMarkdownPage,
      [](QWidget* parent) -> std::unique_ptr<document::DocumentKindEditor> {
        return std::make_unique<MarkdownPageViewer>(parent);
      });
}

}  // namespace cppwiki::gui
