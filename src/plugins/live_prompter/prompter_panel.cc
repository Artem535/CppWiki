#include "plugins/live_prompter/prompter_panel.h"

#include <QFont>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QTimer>
#include <QVBoxLayout>
#include <utility>

namespace cppwiki::plugins {

PrompterPanel::PrompterPanel(Provider provider, QWidget* parent)
    : QWidget(parent), provider_(std::move(provider)) {
  setObjectName(QStringLiteral("prompter-panel"));
  auto* layout = new QVBoxLayout(this);

  title_label_ = new QLabel(QStringLiteral("Live hints"), this);
  title_label_->setObjectName(QStringLiteral("prompter-title"));
  QFont title_font = title_label_->font();
  title_font.setPointSizeF(title_font.pointSizeF() * 1.25);
  title_label_->setFont(title_font);
  layout->addWidget(title_label_);

  status_label_ = new QLabel(QStringLiteral("Waiting for speech."), this);
  status_label_->setObjectName(QStringLiteral("prompter-status"));
  layout->addWidget(status_label_);

  hints_list_ = new QListWidget(this);
  hints_list_->setObjectName(QStringLiteral("prompter-hints"));
  hints_list_->setWordWrap(true);
  layout->addWidget(hints_list_, 1);

  timer_ = new QTimer(this);
  timer_->setInterval(50);
  connect(timer_, &QTimer::timeout, this, [this] { Refresh(); });
  timer_->start();
}

PrompterPanel::~PrompterPanel() = default;

void PrompterPanel::Refresh() {
  if (!provider_) {
    return;
  }
  auto hints = provider_();
  if (hints == shown_) {
    return;
  }
  shown_ = std::move(hints);
  hints_list_->clear();
  for (const auto& hint : shown_) {
    auto* item = new QListWidgetItem(hint.text, hints_list_);
    item->setToolTip(hint.evidence_ids.join(QStringLiteral(", ")));
  }
  status_label_->setText(shown_.empty() ? QStringLiteral("Waiting for speech.")
                                        : QStringLiteral("%1 live hint(s)").arg(shown_.size()));
}

}  // namespace cppwiki::plugins
