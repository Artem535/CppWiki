#include "plugins/mail/mail_dialogs.h"

#include <QClipboard>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStringList>
#include <QVBoxLayout>
#include <string>
#include <utility>

namespace cppwiki::plugins::mail {
namespace {

auto QStr(std::string_view value) -> QString {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

}  // namespace

MailInvitationDialog::MailInvitationDialog(const cppwiki::mail::MailInvitation& invitation,
                                           bool allow_queue, QWidget* parent)
    : QDialog(parent), invitation_(invitation) {
  setWindowTitle(QStringLiteral("Calendar invitation"));
  setModal(true);
  resize(760, 680);
  auto* root = new QVBoxLayout(this);

  QStringList recipients;
  for (const auto& recipient : invitation.recipients) {
    recipients << (recipient.name.empty() ? QStr(recipient.email)
                                          : QStringLiteral("%1 <%2>").arg(QStr(recipient.name),
                                                                          QStr(recipient.email)));
  }
  auto* recipients_label =
      new QLabel(QStringLiteral("To: %1").arg(recipients.join(QStringLiteral(", "))), this);
  recipients_label->setWordWrap(true);
  root->addWidget(recipients_label);

  auto* subject = new QLineEdit(QStr(invitation.subject), this);
  subject->setObjectName(QStringLiteral("mailInvitationSubject"));
  subject->setReadOnly(true);
  root->addWidget(subject);
  subject_edit_ = subject;

  body_edit_ = new QPlainTextEdit(QStr(invitation.body), this);
  body_edit_->setObjectName(QStringLiteral("mailInvitationBody"));
  body_edit_->setReadOnly(true);
  body_edit_->setMaximumHeight(120);
  root->addWidget(body_edit_);

  auto* ics_label = new QLabel(QStringLiteral("iCalendar attachment"), this);
  root->addWidget(ics_label);
  ics_edit_ = new QPlainTextEdit(QStr(invitation.ics), this);
  ics_edit_->setObjectName(QStringLiteral("mailInvitationIcs"));
  ics_edit_->setReadOnly(true);
  ics_edit_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
  root->addWidget(ics_edit_, 1);

  auto* buttons = new QHBoxLayout();
  copy_button_ = new QPushButton(QStringLiteral("Copy .ics"), this);
  copy_button_->setObjectName(QStringLiteral("mailInvitationCopy"));
  save_button_ = new QPushButton(QStringLiteral("Save .ics..."), this);
  save_button_->setObjectName(QStringLiteral("mailInvitationSave"));
  buttons->addWidget(copy_button_);
  buttons->addWidget(save_button_);
  buttons->addStretch(1);
  queue_button_ = new QPushButton(QStringLiteral("Queue invitation"), this);
  queue_button_->setObjectName(QStringLiteral("mailInvitationQueue"));
  queue_button_->setVisible(allow_queue);
  auto* close_button = new QPushButton(QStringLiteral("Close"), this);
  buttons->addWidget(queue_button_);
  buttons->addWidget(close_button);
  root->addLayout(buttons);

  connect(copy_button_, &QPushButton::clicked, this, [this] { CopyIcs(); });
  connect(save_button_, &QPushButton::clicked, this, [this] { SaveIcs(); });
  connect(queue_button_, &QPushButton::clicked, this, &QDialog::accept);
  connect(close_button, &QPushButton::clicked, this, &QDialog::reject);
}

void MailInvitationDialog::CopyIcs() {
  if (auto* clipboard = QGuiApplication::clipboard()) {
    clipboard->setText(QStr(invitation_.ics));
  }
}

void MailInvitationDialog::SaveIcs() {
  const auto default_name = QString::fromStdString(invitation_.event_title + ".ics");
  const auto path = QFileDialog::getSaveFileName(this, QStringLiteral("Save invitation"),
                                                 default_name, QStringLiteral("iCalendar (*.ics)"));
  if (path.isEmpty()) {
    return;
  }
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    QMessageBox::warning(this, QStringLiteral("Save invitation"),
                         QStringLiteral("Could not write to %1.").arg(path));
    return;
  }
  file.write(invitation_.ics.data(), static_cast<qint64>(invitation_.ics.size()));
}

}  // namespace cppwiki::plugins::mail
