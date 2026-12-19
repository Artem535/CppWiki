#include "gui/unified_search_dialog.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QString>
#include <QStringList>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>
#include <QWidget>
#include <utility>

namespace cppwiki::gui {
namespace {

auto ProviderLabel(const plugins::SearchProviderResult& result) -> QString {
  if (result.provider_name.empty()) {
    return QString::fromStdString(result.provider_id);
  }
  return QString::fromStdString(result.provider_name);
}

}  // namespace

UnifiedSearchDialog::UnifiedSearchDialog(SearchFunction search, QWidget* parent)
    : QDialog(parent), search_(std::move(search)) {
  setWindowTitle(QStringLiteral("Search"));
  resize(820, 440);

  auto* layout = new QVBoxLayout(this);
  auto* query_row = new QHBoxLayout();
  query_edit_ = new QLineEdit(this);
  query_edit_->setObjectName(QStringLiteral("unifiedSearchQuery"));
  query_edit_->setPlaceholderText(QStringLiteral("Search workspace"));
  query_edit_->setClearButtonEnabled(true);
  query_row->addWidget(query_edit_, 1);
  auto* search_button = new QPushButton(QStringLiteral("Search"), this);
  search_button->setObjectName(QStringLiteral("unifiedSearchButton"));
  query_row->addWidget(search_button);
  layout->addLayout(query_row);

  status_label_ = new QLabel(QStringLiteral("Enter a search query."), this);
  status_label_->setObjectName(QStringLiteral("unifiedSearchStatus"));
  status_label_->setWordWrap(true);
  layout->addWidget(status_label_);

  results_ = new QTreeWidget(this);
  results_->setObjectName(QStringLiteral("unifiedSearchResults"));
  results_->setColumnCount(6);
  results_->setHeaderLabels({QStringLiteral("Title"), QStringLiteral("Kind"),
                             QStringLiteral("Provider"), QStringLiteral("Score"),
                             QStringLiteral("Span"), QStringLiteral("Snippet")});
  results_->setRootIsDecorated(false);
  results_->setAlternatingRowColors(true);
  results_->setSelectionBehavior(QAbstractItemView::SelectRows);
  results_->header()->setStretchLastSection(true);
  layout->addWidget(results_, 1);

  connect(search_button, &QPushButton::clicked, this, [this] { RunSearch(); });
  connect(query_edit_, &QLineEdit::returnPressed, this, [this] { RunSearch(); });
}

UnifiedSearchDialog::~UnifiedSearchDialog() = default;

void UnifiedSearchDialog::RunSearch() {
  results_->clear();
  const auto query = query_edit_->text().trimmed();
  if (query.isEmpty()) {
    status_label_->setText(QStringLiteral("Enter a search query."));
    return;
  }
  if (!search_) {
    status_label_->setText(QStringLiteral("No search providers are available."));
    return;
  }

  const auto provider_results = search_(query.toStdString());
  if (provider_results.empty()) {
    status_label_->setText(QStringLiteral("No search providers are available."));
    return;
  }

  int hit_count = 0;
  int provider_count = 0;
  int no_data_count = 0;
  int error_count = 0;
  for (const auto& provider : provider_results) {
    const auto label = ProviderLabel(provider);
    ++provider_count;
    if (provider.response.status == plugins::SearchStatus::kNoData) {
      ++no_data_count;
      auto* item = new QTreeWidgetItem(results_);
      item->setText(0, label);
      item->setText(2, label);
      item->setText(5, provider.response.message.empty()
                           ? QStringLiteral("No searchable data is available.")
                           : QString::fromStdString(provider.response.message));
      continue;
    }
    if (provider.response.status == plugins::SearchStatus::kError) {
      ++error_count;
      auto* item = new QTreeWidgetItem(results_);
      item->setText(0, label);
      item->setText(2, label);
      item->setText(5, provider.response.message.empty()
                           ? QStringLiteral("The search provider failed.")
                           : QString::fromStdString(provider.response.message));
      continue;
    }
    if (provider.response.hits.empty()) {
      auto* item = new QTreeWidgetItem(results_);
      item->setText(0, label);
      item->setText(2, label);
      item->setText(5, QStringLiteral("No matches."));
      continue;
    }
    for (const auto& hit : provider.response.hits) {
      ++hit_count;
      auto* item = new QTreeWidgetItem(results_);
      item->setText(0, hit.title.empty() ? QString::fromStdString(hit.document_id)
                                         : QString::fromStdString(hit.title));
      item->setText(1, QString::fromStdString(hit.kind));
      item->setText(2, label);
      item->setText(3, QString::number(hit.score, 'f', 2));
      item->setText(4, QStringLiteral("%1..%2").arg(hit.span_start).arg(hit.span_end));
      item->setText(5, QString::fromStdString(hit.snippet));
      item->setToolTip(0, QStringLiteral("Document: %1 (%2)")
                              .arg(QString::fromStdString(hit.document_id),
                                   QString::fromStdString(hit.workspace_id)));
    }
  }

  QStringList status;
  status << QStringLiteral("%1 result(s) from %2 provider(s).").arg(hit_count).arg(provider_count);
  if (no_data_count > 0) {
    status << QStringLiteral("%1 provider(s) report no data.").arg(no_data_count);
  }
  if (error_count > 0) {
    status << QStringLiteral("%1 provider error(s).").arg(error_count);
  }
  status_label_->setText(status.join(QStringLiteral(" ")));
}

}  // namespace cppwiki::gui
