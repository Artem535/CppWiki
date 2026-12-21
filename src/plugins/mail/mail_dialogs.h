#ifndef CPPWIKI_SRC_PLUGINS_MAIL_MAIL_DIALOGS_H_
#define CPPWIKI_SRC_PLUGINS_MAIL_MAIL_DIALOGS_H_

#include <QDialog>

#include "mail/mail_invitation.h"

class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QWidget;

namespace cppwiki::plugins::mail {

// Preview of a generated invitation. Copy/save are always available; queueing is shown only
// when creating a new invitation (not when previewing an existing outbox entry).
class MailInvitationDialog final : public QDialog {
 public:
  MailInvitationDialog(const cppwiki::mail::MailInvitation& invitation, bool allow_queue,
                       QWidget* parent = nullptr);

 private:
  void CopyIcs();
  void SaveIcs();

  cppwiki::mail::MailInvitation invitation_;
  QLineEdit* subject_edit_ = nullptr;
  QPlainTextEdit* body_edit_ = nullptr;
  QPlainTextEdit* ics_edit_ = nullptr;
  QPushButton* copy_button_ = nullptr;
  QPushButton* save_button_ = nullptr;
  QPushButton* queue_button_ = nullptr;
};

}  // namespace cppwiki::plugins::mail

#endif  // CPPWIKI_SRC_PLUGINS_MAIL_MAIL_DIALOGS_H_
