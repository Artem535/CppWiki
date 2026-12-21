#include "gui/document_editor_host.h"

#include <QStackedWidget>
#include <QVBoxLayout>
#include <utility>

#include "document/document_kind_editor.h"
#include "document/document_kind_registry.h"

namespace cppwiki::gui {

DocumentEditorHost::DocumentEditorHost(QWidget* web_editor, QWidget* parent)
    : QWidget(parent), stack_(new QStackedWidget(this)), web_editor_(web_editor) {
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  layout->addWidget(stack_);
  stack_->addWidget(web_editor_);
}

DocumentEditorHost::~DocumentEditorHost() = default;

auto DocumentEditorHost::Show(const document::DocumentKind& kind) -> document::DocumentKindEditor* {
  auto* editor = NativeEditor(kind);
  if (editor == nullptr) {
    editor = CreateNativeEditor(kind);
  }
  stack_->setCurrentWidget(editor == nullptr ? web_editor_ : editor->Widget());
  return editor;
}

auto DocumentEditorHost::NativeEditor(const document::DocumentKind& kind) const
    -> document::DocumentKindEditor* {
  const auto found = native_editors_.find(std::string(kind.key()));
  return found == native_editors_.end() ? nullptr : found->second.editor.get();
}

auto DocumentEditorHost::IsShowingWebEditor() const -> bool {
  return stack_ != nullptr && stack_->currentWidget() == web_editor_;
}

auto DocumentEditorHost::CreateNativeEditor(const document::DocumentKind& kind)
    -> document::DocumentKindEditor* {
  const auto* descriptor = document::DocumentKindRegistry::Default().Find(kind);
  if (descriptor == nullptr || !descriptor->editor_factory) {
    return nullptr;
  }

  auto editor = descriptor->editor_factory(stack_);
  if (editor == nullptr || editor->Widget() == nullptr) {
    // A factory that produces nothing leaves the kind on the web editor.
    return nullptr;
  }

  editor->SetEditedHandler([this, kind]() { emit documentEdited(kind); });
  stack_->addWidget(editor->Widget());

  const auto key = std::string(kind.key());
  return native_editors_.emplace(key, NativeEditorSlot{.editor = std::move(editor)})
      .first->second.editor.get();
}

}  // namespace cppwiki::gui
