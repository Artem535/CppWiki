#include "plugins/calendar/calendar_dialogs.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QDateTimeEdit>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QTimeZone>
#include <QVBoxLayout>
#include <QWidget>
#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "calendar/calendar_recurrence.h"
#include "document/calendar_entities_schema.h"

namespace cppwiki::plugins::calendar {
namespace {

auto QStr(std::string_view value) -> QString {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

auto QDateTimeFor(const std::string& value, const QDateTime& fallback) -> QDateTime {
  const auto parsed = cppwiki::calendar::ParseCalendarDateTime(value);
  return parsed.isValid() ? parsed : fallback;
}

auto MakeListItem(const std::string& id, const std::string& name, bool checked)
    -> QListWidgetItem* {
  auto* item = new QListWidgetItem(name.empty() ? QStr(id) : QStr(name));
  item->setData(Qt::UserRole, QStr(id));
  item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
  item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
  return item;
}

auto HasParticipant(const document::CalendarEventDocument& event,
                    document::CalendarParticipantType type, const std::string& id) -> bool {
  return std::any_of(event.participants.begin(), event.participants.end(),
                     [type, &id](const document::CalendarParticipant& participant) {
                       return participant.type == type && participant.id == id;
                     });
}

auto SelectedIds(const QListWidget* list) -> std::vector<std::string> {
  std::vector<std::string> ids;
  for (int row = 0; row < list->count(); ++row) {
    const auto* item = list->item(row);
    if (item->checkState() == Qt::Checked) {
      ids.push_back(item->data(Qt::UserRole).toString().toStdString());
    }
  }
  return ids;
}

auto SelectedId(const QListWidget* list) -> std::string {
  const auto* item = list->currentItem();
  return item == nullptr ? std::string() : item->data(Qt::UserRole).toString().toStdString();
}

auto ParticipantListBox(const QString& title, QWidget* parent, QListWidget** list) -> QGroupBox* {
  auto* box = new QGroupBox(title, parent);
  auto* layout = new QVBoxLayout(box);
  *list = new QListWidget(box);
  (*list)->setMinimumHeight(110);
  layout->addWidget(*list);
  return box;
}

}  // namespace

CalendarEventDialog::CalendarEventDialog(
    const document::CalendarEventDocument& event,
    const std::vector<cppwiki::calendar::ClientProfileEntry>& clients,
    const std::vector<cppwiki::calendar::ColleagueProfileEntry>& colleagues,
    const std::vector<cppwiki::calendar::ColleagueGroupEntry>& groups, bool allow_recurrence,
    QWidget* parent)
    : QDialog(parent),
      exclusions_(event.recurrence.exclusions),
      all_day_(event.all_day),
      allow_recurrence_(allow_recurrence) {
  setWindowTitle(QStringLiteral("Calendar event"));
  setModal(true);
  resize(680, 700);
  auto* root = new QVBoxLayout(this);
  auto* form = new QFormLayout();
  root->addLayout(form);

  title_edit_ = new QLineEdit(this);
  title_edit_->setObjectName(QStringLiteral("calendarEventTitle"));
  title_edit_->setText(QStr(event.title));
  form->addRow(QStringLiteral("Title"), title_edit_);

  description_edit_ = new QPlainTextEdit(this);
  description_edit_->setObjectName(QStringLiteral("calendarEventDescription"));
  description_edit_->setPlainText(QStr(event.description));
  description_edit_->setMaximumHeight(90);
  form->addRow(QStringLiteral("Description"), description_edit_);

  kind_combo_ = new QComboBox(this);
  kind_combo_->setObjectName(QStringLiteral("calendarEventKind"));
  kind_combo_->addItem(QStringLiteral("Work"),
                       static_cast<int>(document::CalendarEventKind::kWork));
  kind_combo_->addItem(QStringLiteral("Personal"),
                       static_cast<int>(document::CalendarEventKind::kPersonal));
  kind_combo_->setCurrentIndex(event.kind == document::CalendarEventKind::kPersonal ? 1 : 0);
  form->addRow(QStringLiteral("Type"), kind_combo_);

  const auto fallback = QDateTime::currentDateTime();
  const auto start = QDateTimeFor(event.start, QDateTime(fallback.date(), QTime(9, 0)));
  const auto end = QDateTimeFor(event.end, start.addSecs(3600));
  start_edit_ = new QDateTimeEdit(start, this);
  start_edit_->setObjectName(QStringLiteral("calendarEventStart"));
  start_edit_->setCalendarPopup(true);
  start_edit_->setDisplayFormat(QStringLiteral("yyyy-MM-dd HH:mm"));
  form->addRow(QStringLiteral("Start"), start_edit_);
  end_edit_ = new QDateTimeEdit(end, this);
  end_edit_->setObjectName(QStringLiteral("calendarEventEnd"));
  end_edit_->setCalendarPopup(true);
  end_edit_->setDisplayFormat(QStringLiteral("yyyy-MM-dd HH:mm"));
  form->addRow(QStringLiteral("End"), end_edit_);

  timezone_edit_ = new QLineEdit(this);
  timezone_edit_->setObjectName(QStringLiteral("calendarEventTimezone"));
  timezone_edit_->setText(event.timezone.empty() ? QString::fromUtf8(QTimeZone::systemTimeZoneId())
                                                 : QStr(event.timezone));
  form->addRow(QStringLiteral("Time zone"), timezone_edit_);

  frequency_combo_ = new QComboBox(this);
  frequency_combo_->setObjectName(QStringLiteral("calendarEventRecurrence"));
  frequency_combo_->addItem(QStringLiteral("Does not repeat"));
  frequency_combo_->addItem(QStringLiteral("Daily"));
  frequency_combo_->addItem(QStringLiteral("Weekly"));
  frequency_combo_->addItem(QStringLiteral("Monthly"));
  frequency_combo_->addItem(QStringLiteral("Yearly"));
  frequency_combo_->setCurrentIndex(static_cast<int>(event.recurrence.frequency));
  form->addRow(QStringLiteral("Repeat"), frequency_combo_);

  interval_spin_ = new QSpinBox(this);
  interval_spin_->setObjectName(QStringLiteral("calendarEventInterval"));
  interval_spin_->setRange(1, 99);
  interval_spin_->setValue(std::max(1, event.recurrence.interval));
  form->addRow(QStringLiteral("Every"), interval_spin_);

  auto* weekdays_widget = new QWidget(this);
  auto* weekdays_layout = new QHBoxLayout(weekdays_widget);
  weekdays_layout->setContentsMargins(0, 0, 0, 0);
  for (int index = 0; index < 7; ++index) {
    auto* check = new QCheckBox(
        QStringLiteral("Mon Tue Wed Thu Fri Sat Sun").split(QStringLiteral(" "))[index],
        weekdays_widget);
    const auto weekday = index + 1;
    check->setChecked(std::find(event.recurrence.weekdays.begin(), event.recurrence.weekdays.end(),
                                weekday) != event.recurrence.weekdays.end());
    weekday_checks_.push_back(check);
    weekdays_layout->addWidget(check);
  }
  form->addRow(QStringLiteral("Weekdays"), weekdays_widget);

  auto* until_widget = new QWidget(this);
  auto* until_layout = new QHBoxLayout(until_widget);
  until_layout->setContentsMargins(0, 0, 0, 0);
  until_check_ = new QCheckBox(QStringLiteral("Ends on"), until_widget);
  until_date_ = new QDateEdit(until_widget);
  until_date_->setCalendarPopup(true);
  until_date_->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
  if (!event.recurrence.until.empty()) {
    until_check_->setChecked(true);
    until_date_->setDate(QDate::fromString(QStr(event.recurrence.until), Qt::ISODate));
  } else {
    until_date_->setDate(start.date());
  }
  until_layout->addWidget(until_check_);
  until_layout->addWidget(until_date_);
  form->addRow(QStringLiteral("Until"), until_widget);

  auto* participants = new QGroupBox(QStringLiteral("Participants"), this);
  auto* participants_layout = new QHBoxLayout(participants);
  participants_layout->addWidget(
      ParticipantListBox(QStringLiteral("Clients"), participants, &clients_list_));
  participants_layout->addWidget(
      ParticipantListBox(QStringLiteral("Colleagues"), participants, &colleagues_list_));
  participants_layout->addWidget(
      ParticipantListBox(QStringLiteral("Groups"), participants, &groups_list_));
  for (const auto& client : clients) {
    clients_list_->addItem(
        MakeListItem(client.id, client.document.name,
                     HasParticipant(event, document::CalendarParticipantType::kClient, client.id)));
  }
  for (const auto& colleague : colleagues) {
    colleagues_list_->addItem(MakeListItem(
        colleague.id, colleague.document.name,
        HasParticipant(event, document::CalendarParticipantType::kColleague, colleague.id)));
  }
  for (const auto& group : groups) {
    groups_list_->addItem(
        MakeListItem(group.id, group.document.name,
                     HasParticipant(event, document::CalendarParticipantType::kGroup, group.id)));
  }
  root->addWidget(participants);

  const auto update_recurrence = [this]() {
    const auto recurrence = frequency_combo_->currentIndex();
    interval_spin_->setEnabled(allow_recurrence_ && recurrence != 0);
    frequency_combo_->setEnabled(allow_recurrence_);
    for (auto* check : weekday_checks_) {
      check->setEnabled(allow_recurrence_ && recurrence == 2);
    }
    until_check_->setEnabled(allow_recurrence_ && recurrence != 0);
    until_date_->setEnabled(allow_recurrence_ && recurrence != 0 && until_check_->isChecked());
  };
  connect(frequency_combo_, &QComboBox::currentIndexChanged, this,
          [update_recurrence](int) { update_recurrence(); });
  connect(until_check_, &QCheckBox::toggled, this,
          [update_recurrence](bool) { update_recurrence(); });
  update_recurrence();

  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
  connect(buttons, &QDialogButtonBox::accepted, this, &CalendarEventDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  root->addWidget(buttons);
  event_ = event;
}

auto CalendarEventDialog::Event() const -> const document::CalendarEventDocument& {
  return event_;
}

void CalendarEventDialog::accept() {
  auto event = BuildEvent();
  const auto validation =
      document::ValidateCalendarEventSnapshotJson(document::SerializeCalendarEventDocument(event));
  if (validation.error.has_value()) {
    QMessageBox::warning(this, QStringLiteral("Calendar event"), QStr(validation.error->message));
    return;
  }
  event_ = std::move(event);
  QDialog::accept();
}

auto CalendarEventDialog::BuildEvent() const -> document::CalendarEventDocument {
  document::CalendarEventDocument event;
  event.title = title_edit_->text().trimmed().toStdString();
  event.description = description_edit_->toPlainText().toStdString();
  event.kind = static_cast<document::CalendarEventKind>(kind_combo_->currentData().toInt());
  event.start = cppwiki::calendar::FormatCalendarDateTime(start_edit_->dateTime());
  event.end = cppwiki::calendar::FormatCalendarDateTime(end_edit_->dateTime());
  event.timezone = timezone_edit_->text().trimmed().toStdString();
  event.all_day = all_day_;
  event.recurrence.exclusions = exclusions_;
  if (allow_recurrence_) {
    event.recurrence.frequency =
        static_cast<document::CalendarRecurrenceFrequency>(frequency_combo_->currentIndex());
    event.recurrence.interval = interval_spin_->value();
    if (event.recurrence.frequency == document::CalendarRecurrenceFrequency::kWeekly) {
      for (int index = 0; index < static_cast<int>(weekday_checks_.size()); ++index) {
        if (weekday_checks_[static_cast<std::size_t>(index)]->isChecked()) {
          event.recurrence.weekdays.push_back(index + 1);
        }
      }
      if (event.recurrence.weekdays.empty()) {
        event.recurrence.weekdays.push_back(start_edit_->date().dayOfWeek());
      }
    }
    if (until_check_->isChecked()) {
      event.recurrence.until = until_date_->date().toString(Qt::ISODate).toStdString();
      if (event.recurrence.until < event.start.substr(0, 10)) {
        event.recurrence.until = event.start.substr(0, 10);
      }
    }
  }
  auto append = [&event](document::CalendarParticipantType type,
                         const std::vector<std::string>& ids) {
    for (const auto& id : ids) {
      event.participants.push_back(document::CalendarParticipant{.type = type, .id = id});
    }
  };
  append(document::CalendarParticipantType::kClient, SelectedIds(clients_list_));
  append(document::CalendarParticipantType::kColleague, SelectedIds(colleagues_list_));
  append(document::CalendarParticipantType::kGroup, SelectedIds(groups_list_));
  return event;
}

ClientProfileDialog::ClientProfileDialog(const document::ClientProfileDocument& client,
                                         QWidget* parent)
    : QDialog(parent) {
  setWindowTitle(QStringLiteral("Client"));
  setModal(true);
  resize(460, 520);
  auto* root = new QVBoxLayout(this);
  auto* form = new QFormLayout();
  root->addLayout(form);
  name_edit_ = new QLineEdit(QStr(client.name), this);
  email_edit_ = new QLineEdit(QStr(client.email), this);
  phone_edit_ = new QLineEdit(QStr(client.phone), this);
  city_edit_ = new QLineEdit(QStr(client.city), this);
  country_edit_ = new QLineEdit(QStr(client.country), this);
  timezone_edit_ = new QLineEdit(QStr(client.timezone), this);
  birthday_edit_ = new QLineEdit(QStr(client.birthday), this);
  birthday_edit_->setPlaceholderText(QStringLiteral("yyyy-MM-dd"));
  notes_edit_ = new QPlainTextEdit(QStr(client.notes), this);
  notes_edit_->setMaximumHeight(100);
  active_check_ = new QCheckBox(QStringLiteral("Active"), this);
  active_check_->setChecked(client.active);
  form->addRow(QStringLiteral("Name"), name_edit_);
  form->addRow(QStringLiteral("Email"), email_edit_);
  form->addRow(QStringLiteral("Phone"), phone_edit_);
  form->addRow(QStringLiteral("City"), city_edit_);
  form->addRow(QStringLiteral("Country"), country_edit_);
  form->addRow(QStringLiteral("Time zone"), timezone_edit_);
  form->addRow(QStringLiteral("Birthday"), birthday_edit_);
  form->addRow(QStringLiteral("Notes"), notes_edit_);
  form->addRow(QString(), active_check_);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
  connect(buttons, &QDialogButtonBox::accepted, this, &ClientProfileDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  root->addWidget(buttons);
  client_ = client;
}

auto ClientProfileDialog::Client() const -> const document::ClientProfileDocument& {
  return client_;
}

void ClientProfileDialog::accept() {
  auto client = BuildClient();
  const auto validation =
      document::ValidateClientProfileSnapshotJson(document::SerializeClientProfileDocument(client));
  if (validation.error.has_value()) {
    QMessageBox::warning(this, QStringLiteral("Client"), QStr(validation.error->message));
    return;
  }
  client_ = std::move(client);
  QDialog::accept();
}

auto ClientProfileDialog::BuildClient() const -> document::ClientProfileDocument {
  document::ClientProfileDocument client;
  client.name = name_edit_->text().trimmed().toStdString();
  client.email = email_edit_->text().trimmed().toStdString();
  client.phone = phone_edit_->text().trimmed().toStdString();
  client.city = city_edit_->text().trimmed().toStdString();
  client.country = country_edit_->text().trimmed().toStdString();
  client.timezone = timezone_edit_->text().trimmed().toStdString();
  client.birthday = birthday_edit_->text().trimmed().toStdString();
  client.notes = notes_edit_->toPlainText().toStdString();
  client.active = active_check_->isChecked();
  return client;
}

ColleagueProfileDialog::ColleagueProfileDialog(const document::ColleagueProfileDocument& colleague,
                                               QWidget* parent)
    : QDialog(parent) {
  setWindowTitle(QStringLiteral("Colleague"));
  setModal(true);
  resize(460, 380);
  auto* root = new QVBoxLayout(this);
  auto* form = new QFormLayout();
  root->addLayout(form);
  name_edit_ = new QLineEdit(QStr(colleague.name), this);
  email_edit_ = new QLineEdit(QStr(colleague.email), this);
  phone_edit_ = new QLineEdit(QStr(colleague.phone), this);
  notes_edit_ = new QPlainTextEdit(QStr(colleague.notes), this);
  notes_edit_->setMaximumHeight(100);
  form->addRow(QStringLiteral("Name"), name_edit_);
  form->addRow(QStringLiteral("Email"), email_edit_);
  form->addRow(QStringLiteral("Phone"), phone_edit_);
  form->addRow(QStringLiteral("Notes"), notes_edit_);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
  connect(buttons, &QDialogButtonBox::accepted, this, &ColleagueProfileDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  root->addWidget(buttons);
  colleague_ = colleague;
}

auto ColleagueProfileDialog::Colleague() const -> const document::ColleagueProfileDocument& {
  return colleague_;
}

void ColleagueProfileDialog::accept() {
  auto colleague = BuildColleague();
  const auto validation = document::ValidateColleagueProfileSnapshotJson(
      document::SerializeColleagueProfileDocument(colleague));
  if (validation.error.has_value()) {
    QMessageBox::warning(this, QStringLiteral("Colleague"), QStr(validation.error->message));
    return;
  }
  colleague_ = std::move(colleague);
  QDialog::accept();
}

auto ColleagueProfileDialog::BuildColleague() const -> document::ColleagueProfileDocument {
  document::ColleagueProfileDocument colleague;
  colleague.name = name_edit_->text().trimmed().toStdString();
  colleague.email = email_edit_->text().trimmed().toStdString();
  colleague.phone = phone_edit_->text().trimmed().toStdString();
  colleague.notes = notes_edit_->toPlainText().toStdString();
  return colleague;
}

ColleagueGroupDialog::ColleagueGroupDialog(
    const document::ColleagueGroupDocument& group,
    const std::vector<cppwiki::calendar::ColleagueProfileEntry>& colleagues, QWidget* parent)
    : QDialog(parent) {
  setWindowTitle(QStringLiteral("Colleague group"));
  setModal(true);
  resize(420, 460);
  auto* root = new QVBoxLayout(this);
  auto* form = new QFormLayout();
  root->addLayout(form);
  name_edit_ = new QLineEdit(QStr(group.name), this);
  form->addRow(QStringLiteral("Name"), name_edit_);
  colleagues_list_ = new QListWidget(this);
  for (const auto& colleague : colleagues) {
    const auto member = std::find(group.member_ids.begin(), group.member_ids.end(), colleague.id) !=
                        group.member_ids.end();
    colleagues_list_->addItem(MakeListItem(colleague.id, colleague.document.name, member));
  }
  form->addRow(QStringLiteral("Colleagues"), colleagues_list_);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
  connect(buttons, &QDialogButtonBox::accepted, this, &ColleagueGroupDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  root->addWidget(buttons);
  group_ = group;
}

auto ColleagueGroupDialog::Group() const -> const document::ColleagueGroupDocument& {
  return group_;
}

void ColleagueGroupDialog::accept() {
  auto group = BuildGroup();
  const auto validation = document::ValidateColleagueGroupSnapshotJson(
      document::SerializeColleagueGroupDocument(group));
  if (validation.error.has_value()) {
    QMessageBox::warning(this, QStringLiteral("Colleague group"), QStr(validation.error->message));
    return;
  }
  group_ = std::move(group);
  QDialog::accept();
}

auto ColleagueGroupDialog::BuildGroup() const -> document::ColleagueGroupDocument {
  document::ColleagueGroupDocument group;
  group.name = name_edit_->text().trimmed().toStdString();
  group.member_ids = SelectedIds(colleagues_list_);
  return group;
}

ContactManagerDialog::ContactManagerDialog(cppwiki::calendar::CalendarService& service,
                                           QWidget* parent)
    : QDialog(parent), service_(service) {
  setWindowTitle(QStringLiteral("Clients and colleagues"));
  setModal(true);
  resize(620, 460);
  auto* root = new QVBoxLayout(this);
  tabs_ = new QTabWidget(this);
  root->addWidget(tabs_);

  const auto add_page = [this](const QString& title, QListWidget** list, const QString& add_text,
                               const std::function<void()>& add, const std::function<void()>& edit,
                               const std::function<void()>& remove) -> QWidget* {
    auto* page = new QWidget(tabs_);
    auto* layout = new QVBoxLayout(page);
    *list = new QListWidget(page);
    layout->addWidget(*list);
    auto* buttons = new QHBoxLayout();
    auto* add_button = new QPushButton(add_text, page);
    auto* edit_button = new QPushButton(QStringLiteral("Edit"), page);
    auto* delete_button = new QPushButton(QStringLiteral("Delete"), page);
    buttons->addWidget(add_button);
    buttons->addWidget(edit_button);
    buttons->addWidget(delete_button);
    buttons->addStretch(1);
    layout->addLayout(buttons);
    connect(add_button, &QPushButton::clicked, this, add);
    connect(edit_button, &QPushButton::clicked, this, edit);
    connect(delete_button, &QPushButton::clicked, this, remove);
    tabs_->addTab(page, title);
    return page;
  };
  add_page(
      QStringLiteral("Clients"), &clients_list_, QStringLiteral("Add client"),
      [this] { AddClient(); }, [this] { EditClient(); }, [this] { DeleteClient(); });
  add_page(
      QStringLiteral("Colleagues"), &colleagues_list_, QStringLiteral("Add colleague"),
      [this] { AddColleague(); }, [this] { EditColleague(); }, [this] { DeleteColleague(); });
  add_page(
      QStringLiteral("Groups"), &groups_list_, QStringLiteral("Add group"), [this] { AddGroup(); },
      [this] { EditGroup(); }, [this] { DeleteGroup(); });
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  root->addWidget(buttons);
  Reload();
}

void ContactManagerDialog::Reload() {
  std::string error;
  clients_ = service_.LoadClients(&error);
  colleagues_ = service_.LoadColleagues(&error);
  groups_ = service_.LoadGroups(&error);
  clients_list_->clear();
  colleagues_list_->clear();
  groups_list_->clear();
  for (const auto& client : clients_) {
    auto* item = new QListWidgetItem(
        QStr(client.document.name) +
            (client.document.active ? QString() : QStringLiteral(" (inactive)")),
        clients_list_);
    item->setData(Qt::UserRole, QStr(client.id));
  }
  for (const auto& colleague : colleagues_) {
    auto* item = new QListWidgetItem(QStr(colleague.document.name), colleagues_list_);
    item->setData(Qt::UserRole, QStr(colleague.id));
  }
  for (const auto& group : groups_) {
    auto* item = new QListWidgetItem(QStr(group.document.name), groups_list_);
    item->setData(Qt::UserRole, QStr(group.id));
  }
  if (!error.empty()) {
    ShowError(error);
  }
}

void ContactManagerDialog::ShowError(const std::string& error) {
  if (!error.empty()) {
    QMessageBox::warning(this, QStringLiteral("Calendar"), QStr(error));
  }
}

void ContactManagerDialog::AddClient() {
  ClientProfileDialog dialog(document::ClientProfileDocument{}, this);
  if (dialog.exec() != QDialog::Accepted) {
    return;
  }
  std::string error;
  if (!service_.CreateClient(dialog.Client(), &error)) {
    ShowError(error);
  }
  Reload();
}

void ContactManagerDialog::EditClient() {
  const auto id = SelectedId(clients_list_);
  if (id.empty()) {
    return;
  }
  const auto found = std::find_if(clients_.begin(), clients_.end(),
                                  [&id](const auto& entry) { return entry.id == id; });
  if (found == clients_.end()) {
    return;
  }
  ClientProfileDialog dialog(found->document, this);
  if (dialog.exec() != QDialog::Accepted) {
    return;
  }
  std::string error;
  if (!service_.UpdateClient(id, dialog.Client(), &error)) {
    ShowError(error);
  }
  Reload();
}

void ContactManagerDialog::DeleteClient() {
  const auto id = SelectedId(clients_list_);
  if (id.empty()) {
    return;
  }
  if (QMessageBox::question(this, QStringLiteral("Delete client"),
                            QStringLiteral("Move this client to trash?")) != QMessageBox::Yes) {
    return;
  }
  std::string error;
  if (!service_.DeleteClient(id, &error)) {
    ShowError(error);
  }
  Reload();
}

void ContactManagerDialog::AddColleague() {
  ColleagueProfileDialog dialog(document::ColleagueProfileDocument{}, this);
  if (dialog.exec() != QDialog::Accepted) {
    return;
  }
  std::string error;
  if (!service_.CreateColleague(dialog.Colleague(), &error)) {
    ShowError(error);
  }
  Reload();
}

void ContactManagerDialog::EditColleague() {
  const auto id = SelectedId(colleagues_list_);
  if (id.empty()) {
    return;
  }
  const auto found = std::find_if(colleagues_.begin(), colleagues_.end(),
                                  [&id](const auto& entry) { return entry.id == id; });
  if (found == colleagues_.end()) {
    return;
  }
  ColleagueProfileDialog dialog(found->document, this);
  if (dialog.exec() != QDialog::Accepted) {
    return;
  }
  std::string error;
  if (!service_.UpdateColleague(id, dialog.Colleague(), &error)) {
    ShowError(error);
  }
  Reload();
}

void ContactManagerDialog::DeleteColleague() {
  const auto id = SelectedId(colleagues_list_);
  if (id.empty()) {
    return;
  }
  if (QMessageBox::question(this, QStringLiteral("Delete colleague"),
                            QStringLiteral("Move this colleague to trash?")) != QMessageBox::Yes) {
    return;
  }
  std::string error;
  if (!service_.DeleteColleague(id, &error)) {
    ShowError(error);
  }
  Reload();
}

void ContactManagerDialog::AddGroup() {
  ColleagueGroupDialog dialog(document::ColleagueGroupDocument{}, colleagues_, this);
  if (dialog.exec() != QDialog::Accepted) {
    return;
  }
  std::string error;
  if (!service_.CreateGroup(dialog.Group(), &error)) {
    ShowError(error);
  }
  Reload();
}

void ContactManagerDialog::EditGroup() {
  const auto id = SelectedId(groups_list_);
  if (id.empty()) {
    return;
  }
  const auto found = std::find_if(groups_.begin(), groups_.end(),
                                  [&id](const auto& entry) { return entry.id == id; });
  if (found == groups_.end()) {
    return;
  }
  ColleagueGroupDialog dialog(found->document, colleagues_, this);
  if (dialog.exec() != QDialog::Accepted) {
    return;
  }
  std::string error;
  if (!service_.UpdateGroup(id, dialog.Group(), &error)) {
    ShowError(error);
  }
  Reload();
}

void ContactManagerDialog::DeleteGroup() {
  const auto id = SelectedId(groups_list_);
  if (id.empty()) {
    return;
  }
  if (QMessageBox::question(this, QStringLiteral("Delete group"),
                            QStringLiteral("Move this group to trash?")) != QMessageBox::Yes) {
    return;
  }
  std::string error;
  if (!service_.DeleteGroup(id, &error)) {
    ShowError(error);
  }
  Reload();
}

}  // namespace cppwiki::plugins::calendar
