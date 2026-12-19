#include "gui/markdown/markdown_page_viewer.h"

#include <QFont>
#include <QLabel>
#include <QStringList>
#include <QTextBrowser>
#include <QVBoxLayout>
#include <QWidget>
#include <string>
#include <string_view>
#include <utility>

#include "document/markdown_page_schema.h"

namespace cppwiki::gui {

MarkdownPageViewer::MarkdownPageViewer(QWidget* parent) {
  widget_ = new QWidget(parent);
  auto* layout = new QVBoxLayout(widget_);
  layout->setContentsMargins(24, 24, 24, 24);
  layout->setSpacing(10);

  title_label_ = new QLabel(widget_);
  title_label_->setObjectName(QStringLiteral("markdown-page-title"));
  title_label_->setTextFormat(Qt::PlainText);
  QFont title_font = title_label_->font();
  title_font.setPointSizeF(title_font.pointSizeF() * 1.5);
  title_font.setBold(true);
  title_label_->setFont(title_font);
  layout->addWidget(title_label_);

  metadata_label_ = new QLabel(widget_);
  metadata_label_->setObjectName(QStringLiteral("markdown-page-metadata"));
  metadata_label_->setTextFormat(Qt::PlainText);
  metadata_label_->setWordWrap(true);
  layout->addWidget(metadata_label_);

  body_view_ = new QTextBrowser(widget_);
  body_view_->setObjectName(QStringLiteral("markdown-page-body"));
  body_view_->setReadOnly(true);
  body_view_->setOpenLinks(false);
  layout->addWidget(body_view_, 1);
}

MarkdownPageViewer::~MarkdownPageViewer() = default;

auto MarkdownPageViewer::Widget() const -> QWidget* {
  return widget_;
}

void MarkdownPageViewer::Load(const QByteArray& raw_snapshot_json) {
  raw_snapshot_json_ = raw_snapshot_json;
  document::MarkdownPageDocument page;
  std::string error;
  if (!document::ParseMarkdownPageDocument(
          std::string_view(raw_snapshot_json.constData(),
                           static_cast<std::size_t>(raw_snapshot_json.size())),
          &page, &error)) {
    title_label_->setText(QStringLiteral("Markdown page"));
    metadata_label_->setText(QStringLiteral("This imported page could not be loaded: %1")
                                 .arg(QString::fromStdString(error)));
    body_view_->clear();
    return;
  }

  title_label_->setText(QString::fromStdString(page.title));
  QStringList metadata;
  if (!page.source.system.empty()) {
    metadata << QStringLiteral("Source: %1").arg(QString::fromStdString(page.source.system));
  }
  if (!page.source.collection_name.empty() || !page.source.collection_id.empty()) {
    metadata << QStringLiteral("Collection: %1 (%2)")
                    .arg(QString::fromStdString(page.source.collection_name),
                         QString::fromStdString(page.source.collection_id));
  }
  if (!page.source.url.empty()) {
    metadata << QStringLiteral("Source URL: %1").arg(QString::fromStdString(page.source.url));
  }
  if (!page.source.revision.empty()) {
    metadata << QStringLiteral("Revision: %1").arg(QString::fromStdString(page.source.revision));
  }
  if (!page.source.updated_at.empty()) {
    metadata << QStringLiteral("Updated: %1").arg(QString::fromStdString(page.source.updated_at));
  }
  metadata_label_->setText(metadata.join(QStringLiteral("\n")));
  body_view_->setMarkdown(QString::fromStdString(page.markdown));
}

auto MarkdownPageViewer::Snapshot() const -> QByteArray {
  return raw_snapshot_json_;
}

void MarkdownPageViewer::SetEditedHandler(std::function<void()> handler) {
  edited_handler_ = std::move(handler);
}

}  // namespace cppwiki::gui
