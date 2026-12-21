#include "plugins/mail/mail_view.h"

#include <QClipboard>
#include <QFile>
#include <QFileDialog>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QStringList>
#include <QVBoxLayout>
#include <QWidget>
#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "document/calendar_entities_schema.h"
#include "mail/ews_calendar_sync.h"
#include "mail/ews_transport.h"
#include "mail/mail_invitation.h"
#include "plugins/mail/mail_dialogs.h"

namespace cppwiki::plugins::mail {
namespace {

auto QStr(std::string_view value) -> QString {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

auto ParseEvent(std::string_view body, document::CalendarEventDocument* event, std::string* error)
    -> bool {
  return document::ParseCalendarEventDocument(body, event, error);
}

auto ParseClient(std::string_view body, document::ClientProfileDocument* client, std::string* error)
    -> bool {
  return document::ParseClientProfileDocument(body, client, error);
}

auto ParseColleague(std::string_view body, document::ColleagueProfileDocument* colleague,
                    std::string* error) -> bool {
  return document::ParseColleagueProfileDocument(body, colleague, error);
}

auto ParseGroup(std::string_view body, document::ColleagueGroupDocument* group, std::string* error)
    -> bool {
  return document::ParseColleagueGroupDocument(body, group, error);
}

}  // namespace

MailView::MailView(IPluginContext& context, std::vector<std::string> ews_allowed_hosts,
                   QWidget* parent)
    : QWidget(parent), context_(context), ews_allowed_hosts_(std::move(ews_allowed_hosts)) {
  BuildUi();
  Reload();
}

MailView::~MailView() = default;

void MailView::BuildUi() {
  auto* root = new QVBoxLayout(this);
  root->setContentsMargins(16, 16, 16, 16);
  root->setSpacing(10);

  auto* title = new QLabel(QStringLiteral("Mail and calendar invitations"), this);
  QFont title_font = title->font();
  title_font.setBold(true);
  title->setFont(title_font);
  root->addWidget(title);
  auto* hint =
      new QLabel(QStringLiteral("Invitations are generated as iCalendar files and queued locally. "
                                "EWS on-prem transport sends queued invitations and imports the "
                                "default Exchange calendar when configured in Settings -> Mail."),
                 this);
  hint->setWordWrap(true);
  root->addWidget(hint);

  auto* panels = new QHBoxLayout();
  root->addLayout(panels, 1);

  auto* events_panel = new QVBoxLayout();
  auto* events_label = new QLabel(QStringLiteral("Calendar events"), this);
  events_label->setObjectName(QStringLiteral("mailEventsLabel"));
  event_list_ = new QListWidget(this);
  event_list_->setObjectName(QStringLiteral("mailEventList"));
  auto* create_button = new QPushButton(QStringLiteral("Create invitation"), this);
  create_button->setObjectName(QStringLiteral("mailCreateInvitation"));
  events_panel->addWidget(events_label);
  events_panel->addWidget(event_list_, 1);
  events_panel->addWidget(create_button);
  panels->addLayout(events_panel, 1);

  auto* outbox_panel = new QVBoxLayout();
  auto* outbox_label = new QLabel(QStringLiteral("Local outbox"), this);
  outbox_label->setObjectName(QStringLiteral("mailOutboxLabel"));
  outbox_list_ = new QListWidget(this);
  outbox_list_->setObjectName(QStringLiteral("mailOutboxList"));
  outbox_panel->addWidget(outbox_label);
  outbox_panel->addWidget(outbox_list_, 1);
  auto* outbox_buttons = new QHBoxLayout();
  auto* preview_button = new QPushButton(QStringLiteral("Preview"), this);
  preview_button->setObjectName(QStringLiteral("mailPreviewInvitation"));
  auto* copy_button = new QPushButton(QStringLiteral("Copy .ics"), this);
  copy_button->setObjectName(QStringLiteral("mailCopyIcs"));
  auto* save_button = new QPushButton(QStringLiteral("Save .ics..."), this);
  save_button->setObjectName(QStringLiteral("mailSaveIcs"));
  auto* delete_button = new QPushButton(QStringLiteral("Delete"), this);
  delete_button->setObjectName(QStringLiteral("mailDeleteInvitation"));
  auto* send_button = new QPushButton(QStringLiteral("Send queued via EWS"), this);
  send_button->setObjectName(QStringLiteral("mailSendQueued"));
  outbox_buttons->addWidget(preview_button);
  outbox_buttons->addWidget(copy_button);
  outbox_buttons->addWidget(save_button);
  outbox_buttons->addWidget(delete_button);
  outbox_buttons->addWidget(send_button);
  outbox_buttons->addStretch(1);
  outbox_panel->addLayout(outbox_buttons);
  panels->addLayout(outbox_panel, 1);

  auto* actions = new QHBoxLayout();
  auto* refresh_button = new QPushButton(QStringLiteral("Refresh"), this);
  refresh_button->setObjectName(QStringLiteral("mailRefresh"));
  auto* sync_button = new QPushButton(QStringLiteral("Sync Exchange calendar"), this);
  sync_button->setObjectName(QStringLiteral("mailSyncEwsCalendar"));
  actions->addWidget(refresh_button);
  actions->addWidget(sync_button);
  actions->addStretch(1);
  root->addLayout(actions);
  status_label_ = new QLabel(this);
  status_label_->setObjectName(QStringLiteral("mailStatus"));
  status_label_->setWordWrap(true);
  root->addWidget(status_label_);

  connect(create_button, &QPushButton::clicked, this, [this] { CreateInvitation(); });
  connect(preview_button, &QPushButton::clicked, this, [this] { PreviewOutbox(); });
  connect(copy_button, &QPushButton::clicked, this, [this] { CopyOutboxIcs(); });
  connect(save_button, &QPushButton::clicked, this, [this] { SaveOutboxIcs(); });
  connect(delete_button, &QPushButton::clicked, this, [this] { DeleteOutbox(); });
  connect(send_button, &QPushButton::clicked, this, [this] { SendQueuedInvitations(); });
  connect(refresh_button, &QPushButton::clicked, this, [this] { Reload(); });
  connect(sync_button, &QPushButton::clicked, this, [this] { SyncEwsCalendar(); });
  connect(event_list_, &QListWidget::itemDoubleClicked, this,
          [this](QListWidgetItem*) { CreateInvitation(); });
  connect(outbox_list_, &QListWidget::itemDoubleClicked, this,
          [this](QListWidgetItem*) { PreviewOutbox(); });
}

auto MailView::OutboxPath() const -> std::filesystem::path {
  const auto root = context_.Storage().Root();
  return root.empty() ? std::filesystem::path() : root / "outbox.json";
}

void MailView::ShowError(const std::string& error) {
  if (!error.empty()) {
    QMessageBox::warning(this, QStringLiteral("Mail"), QStr(error));
  }
}

void MailView::Reload() {
  std::string error;
  events_.clear();
  clients_.clear();
  colleagues_.clear();
  groups_.clear();
  for (const auto& entry : context_.Documents().ListDocuments()) {
    const auto body = context_.Documents().Read(entry.kind, entry.id);
    if (!body) {
      continue;
    }
    const auto view = std::string_view(*body);
    if (entry.kind == document::DocumentKind::kCalendarEvent.key()) {
      EventEntry event;
      event.id = entry.id;
      event.content_version = entry.content_version;
      if (ParseEvent(view, &event.document, &error)) {
        events_.push_back(std::move(event));
      }
    } else if (entry.kind == document::DocumentKind::kClientProfile.key()) {
      cppwiki::calendar::ClientProfileEntry client;
      client.id = entry.id;
      client.content_version = entry.content_version;
      if (ParseClient(view, &client.document, &error)) {
        clients_.push_back(std::move(client));
      }
    } else if (entry.kind == document::DocumentKind::kColleagueProfile.key()) {
      cppwiki::calendar::ColleagueProfileEntry colleague;
      colleague.id = entry.id;
      colleague.content_version = entry.content_version;
      if (ParseColleague(view, &colleague.document, &error)) {
        colleagues_.push_back(std::move(colleague));
      }
    } else if (entry.kind == document::DocumentKind::kColleagueGroup.key()) {
      cppwiki::calendar::ColleagueGroupEntry group;
      group.id = entry.id;
      group.content_version = entry.content_version;
      if (ParseGroup(view, &group.document, &error)) {
        groups_.push_back(std::move(group));
      }
    }
  }
  std::sort(events_.begin(), events_.end(), [](const auto& left, const auto& right) {
    return left.document.start < right.document.start;
  });

  event_list_->clear();
  for (const auto& event : events_) {
    auto* item = new QListWidgetItem(QStr(event.document.start.substr(0, 16)) +
                                     QStringLiteral("  ") + QStr(event.document.title));
    item->setData(Qt::UserRole, QStr(event.id));
    event_list_->addItem(item);
  }

  cppwiki::mail::MailOutbox outbox(OutboxPath());
  outbox_entries_ = outbox.Load(&error);
  outbox_list_->clear();
  for (const auto& entry : outbox_entries_) {
    auto* item = new QListWidgetItem(QStr(entry.invitation.subject) + QStringLiteral("  [") +
                                     QStr(entry.status) + QStringLiteral("]"));
    item->setData(Qt::UserRole, QStr(entry.id));
    outbox_list_->addItem(item);
  }
  if (!error.empty()) {
    status_label_->setText(QStr(error));
  } else {
    status_label_->setText(QStringLiteral("%1 event(s), %2 queued invitation(s).")
                               .arg(events_.size())
                               .arg(outbox_entries_.size()));
  }
}

auto MailView::SelectedEvent() const -> const EventEntry* {
  const auto row = event_list_->currentRow();
  if (row < 0 || static_cast<std::size_t>(row) >= events_.size()) {
    return nullptr;
  }
  return &events_[static_cast<std::size_t>(row)];
}

auto MailView::SelectedOutbox() const -> const cppwiki::mail::MailOutboxEntry* {
  const auto row = outbox_list_->currentRow();
  if (row < 0 || static_cast<std::size_t>(row) >= outbox_entries_.size()) {
    return nullptr;
  }
  return &outbox_entries_[static_cast<std::size_t>(row)];
}

void MailView::CreateInvitation() {
  const auto* event = SelectedEvent();
  if (event == nullptr) {
    return;
  }
  const auto organizer_name = context_.Settings().Get("organizer_name").value_or(std::string());
  const auto organizer_email = context_.Settings().Get("organizer_email").value_or(std::string());
  std::string error;
  const auto invitation = cppwiki::mail::BuildMailInvitation(
      event->document, event->id, clients_, colleagues_, groups_, organizer_name, organizer_email,
      event->content_version, &error);
  if (!invitation) {
    ShowError(error);
    return;
  }
  MailInvitationDialog dialog(*invitation, true, this);
  if (dialog.exec() != QDialog::Accepted) {
    return;
  }
  cppwiki::mail::MailOutbox outbox(OutboxPath());
  if (!outbox.Queue(*invitation, &error)) {
    ShowError(error);
  }
  Reload();
}

void MailView::PreviewOutbox() {
  const auto* entry = SelectedOutbox();
  if (entry == nullptr) {
    return;
  }
  MailInvitationDialog dialog(entry->invitation, false, this);
  dialog.exec();
}

void MailView::CopyOutboxIcs() {
  const auto* entry = SelectedOutbox();
  if (entry == nullptr) {
    return;
  }
  if (auto* clipboard = QGuiApplication::clipboard()) {
    clipboard->setText(QStr(entry->invitation.ics));
  }
}

void MailView::SaveOutboxIcs() {
  const auto* entry = SelectedOutbox();
  if (entry == nullptr) {
    return;
  }
  const auto path =
      QFileDialog::getSaveFileName(this, QStringLiteral("Save invitation"),
                                   QString::fromStdString(entry->invitation.event_title + ".ics"),
                                   QStringLiteral("iCalendar (*.ics)"));
  if (path.isEmpty()) {
    return;
  }
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    QMessageBox::warning(this, QStringLiteral("Save invitation"),
                         QStringLiteral("Could not write to %1.").arg(path));
    return;
  }
  file.write(entry->invitation.ics.data(), static_cast<qint64>(entry->invitation.ics.size()));
}

void MailView::SendQueuedInvitations() {
  cppwiki::mail::MailOutbox outbox(OutboxPath());
  cppwiki::mail::EwsConfig config;
  config.url = context_.Settings().Get("ews_url").value_or(std::string());
  config.domain = context_.Settings().Get("ews_domain").value_or(std::string());
  config.username = context_.Settings().Get("ews_username").value_or(std::string());
  config.auth = context_.Settings().Get("ews_auth").value_or(std::string("ntlm"));
  config.password = context_.Credentials().Acquire("ews-password").value_or(std::string());
  config.allowed_hosts = ews_allowed_hosts_;

  int sent = 0;
  int failed = 0;
  std::string error;
  if (!cppwiki::mail::SendQueuedEwsInvitations(config, outbox, &sent, &failed, &error)) {
    ShowError(error);
    return;
  }
  Reload();
  if (sent == 0 && failed == 0) {
    status_label_->setText(QStringLiteral("No queued invitations to send."));
  } else {
    status_label_->setText(
        QStringLiteral("EWS send finished: %1 sent, %2 failed.").arg(sent).arg(failed));
  }
}

void MailView::SyncEwsCalendar() {
  cppwiki::mail::EwsConfig ews;
  ews.url = context_.Settings().Get("ews_url").value_or(std::string());
  ews.domain = context_.Settings().Get("ews_domain").value_or(std::string());
  ews.username = context_.Settings().Get("ews_username").value_or(std::string());
  ews.auth = context_.Settings().Get("ews_auth").value_or(std::string("ntlm"));
  ews.password = context_.Credentials().Acquire("ews-password").value_or(std::string());
  ews.allowed_hosts = ews_allowed_hosts_;

  const auto root = context_.Storage().Root();
  cppwiki::mail::EwsCalendarSyncConfig config;
  config.ews = ews;
  config.workspace_id =
      context_.Settings().Get("calendar_workspace_id").value_or(std::string("default"));
  config.state_path = root.empty() ? std::filesystem::path() : root / "ews_calendar_state.json";
  std::string error;
  const auto result = cppwiki::mail::SyncEwsCalendar(config, context_.Documents(), &error);
  if (!result) {
    ShowError(error);
    return;
  }
  Reload();
  status_label_->setText(
      QStringLiteral("Exchange sync: %1 imported, %2 updated, %3 removed, %4 skipped, "
                     "%5 conflict(s).")
          .arg(result->imported)
          .arg(result->updated)
          .arg(result->removed)
          .arg(result->skipped)
          .arg(result->conflicts));
}

void MailView::DeleteOutbox() {
  const auto* entry = SelectedOutbox();
  if (entry == nullptr) {
    return;
  }
  if (QMessageBox::question(this, QStringLiteral("Delete invitation"),
                            QStringLiteral("Remove this queued invitation?")) != QMessageBox::Yes) {
    return;
  }
  std::string error;
  cppwiki::mail::MailOutbox outbox(OutboxPath());
  if (!outbox.Remove(entry->id, &error)) {
    ShowError(error);
  }
  Reload();
}

}  // namespace cppwiki::plugins::mail
