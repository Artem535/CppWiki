#include "plugins/calendar/calendar_view.h"

#include <QComboBox>
#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QStringList>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTime>
#include <QTimeZone>
#include <QVBoxLayout>
#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "calendar/calendar_recurrence.h"
#include "plugins/calendar/calendar_dialogs.h"

namespace cppwiki::plugins::calendar {
namespace {

auto QStr(std::string_view value) -> QString {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

auto FormatTime(const cppwiki::calendar::CalendarOccurrence& occurrence) -> QString {
  return occurrence.event.all_day ? QStringLiteral("All day")
                                  : occurrence.start.time().toString(QStringLiteral("HH:mm"));
}

auto SystemTimezone() -> std::string {
  return QString::fromUtf8(QTimeZone::systemTimeZoneId()).toStdString();
}

}  // namespace

CalendarView::CalendarView(cppwiki::plugins::IPluginContext& context, QWidget* parent)
    : QWidget(parent), context_(context) {
  const auto workspace = context_.Settings().Get("workspace_id");
  service_ = std::make_unique<cppwiki::calendar::CalendarService>(
      context_.Documents(), workspace.value_or(std::string("default")));
  current_month_ = QDate::currentDate();
  current_month_ = QDate(current_month_.year(), current_month_.month(), 1);
  selected_date_ = QDate::currentDate();
  BuildUi();
  Refresh();
}

CalendarView::~CalendarView() = default;

auto CalendarView::CurrentMonth() const -> QDate {
  return current_month_;
}

void CalendarView::BuildUi() {
  auto* root = new QVBoxLayout(this);
  root->setContentsMargins(16, 16, 16, 16);
  root->setSpacing(10);

  auto* toolbar = new QHBoxLayout();
  auto* previous = new QPushButton(QStringLiteral("<"), this);
  previous->setObjectName(QStringLiteral("calendarPreviousMonth"));
  auto* next = new QPushButton(QStringLiteral(">"), this);
  next->setObjectName(QStringLiteral("calendarNextMonth"));
  auto* today = new QPushButton(QStringLiteral("Today"), this);
  today->setObjectName(QStringLiteral("calendarToday"));
  kind_filter_ = new QComboBox(this);
  kind_filter_->setObjectName(QStringLiteral("calendarKindFilter"));
  kind_filter_->addItem(QStringLiteral("All events"));
  kind_filter_->addItem(QStringLiteral("Work"));
  kind_filter_->addItem(QStringLiteral("Personal"));
  month_label_ = new QLabel(this);
  month_label_->setObjectName(QStringLiteral("calendarMonthLabel"));
  month_label_->setMinimumWidth(160);
  auto* new_event = new QPushButton(QStringLiteral("New event"), this);
  new_event->setObjectName(QStringLiteral("calendarNewEvent"));
  auto* contacts = new QPushButton(QStringLiteral("Contacts..."), this);
  contacts->setObjectName(QStringLiteral("calendarContacts"));
  toolbar->addWidget(previous);
  toolbar->addWidget(month_label_);
  toolbar->addWidget(next);
  toolbar->addWidget(today);
  toolbar->addWidget(kind_filter_);
  toolbar->addStretch(1);
  toolbar->addWidget(new_event);
  toolbar->addWidget(contacts);
  root->addLayout(toolbar);
  connect(previous, &QPushButton::clicked, this,
          [this] { SetMonth(current_month_.addMonths(-1)); });
  connect(next, &QPushButton::clicked, this, [this] { SetMonth(current_month_.addMonths(1)); });
  connect(today, &QPushButton::clicked, this, [this] {
    selected_date_ = QDate::currentDate();
    SetMonth(QDate(selected_date_.year(), selected_date_.month(), 1));
  });
  connect(kind_filter_, &QComboBox::currentIndexChanged, this, [this](int) { Refresh(); });
  connect(new_event, &QPushButton::clicked, this, [this] { NewEvent(); });
  connect(contacts, &QPushButton::clicked, this, [this] { ManageContacts(); });

  auto* content = new QHBoxLayout();
  root->addLayout(content, 1);

  grid_ = new QTableWidget(6, 7, this);
  grid_->setObjectName(QStringLiteral("calendarMonthGrid"));
  grid_->setHorizontalHeaderLabels(QStringList{
      QStringLiteral("Mon"), QStringLiteral("Tue"), QStringLiteral("Wed"), QStringLiteral("Thu"),
      QStringLiteral("Fri"), QStringLiteral("Sat"), QStringLiteral("Sun")});
  grid_->verticalHeader()->setVisible(false);
  grid_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
  grid_->horizontalHeader()->setFixedHeight(32);
  grid_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  grid_->setSelectionMode(QAbstractItemView::SingleSelection);
  grid_->setSelectionBehavior(QAbstractItemView::SelectItems);
  grid_->setAlternatingRowColors(false);
  for (int row = 0; row < 6; ++row) {
    grid_->setRowHeight(row, 86);
  }
  content->addWidget(grid_, 1);
  connect(grid_, &QTableWidget::cellClicked, this, [this](int row, int column) {
    const auto* item = grid_->item(row, column);
    if (item == nullptr) {
      return;
    }
    const auto date = QDate::fromString(item->data(Qt::UserRole).toString(), Qt::ISODate);
    if (date.isValid()) {
      SelectDate(date);
    }
  });

  auto* side = new QVBoxLayout();
  selected_date_label_ = new QLabel(this);
  selected_date_label_->setObjectName(QStringLiteral("calendarSelectedDate"));
  event_list_ = new QListWidget(this);
  event_list_->setObjectName(QStringLiteral("calendarEventList"));
  event_list_->setMinimumWidth(280);
  auto* edit = new QPushButton(QStringLiteral("Edit"), this);
  edit->setObjectName(QStringLiteral("calendarEditEvent"));
  auto* remove = new QPushButton(QStringLiteral("Delete"), this);
  remove->setObjectName(QStringLiteral("calendarDeleteEvent"));
  side->addWidget(selected_date_label_);
  side->addWidget(event_list_, 1);
  auto* side_buttons = new QHBoxLayout();
  side_buttons->addWidget(edit);
  side_buttons->addWidget(remove);
  side_buttons->addStretch(1);
  side->addLayout(side_buttons);
  content->addLayout(side, 0);
  connect(edit, &QPushButton::clicked, this, [this] { EditSelectedEvent(); });
  connect(remove, &QPushButton::clicked, this, [this] { DeleteSelectedEvent(); });
  connect(event_list_, &QListWidget::itemDoubleClicked, this,
          [this](QListWidgetItem*) { EditSelectedEvent(); });

  status_label_ = new QLabel(this);
  status_label_->setObjectName(QStringLiteral("calendarStatus"));
  root->addWidget(status_label_);
}

void CalendarView::SetMonth(const QDate& month) {
  current_month_ = QDate(month.year(), month.month(), 1);
  const auto today = QDate::currentDate();
  selected_date_ =
      (today.year() == current_month_.year() && today.month() == current_month_.month())
          ? today
          : current_month_;
  Refresh();
}

void CalendarView::Refresh() {
  std::string error;
  events_ = service_->LoadEvents(&error);
  clients_ = service_->LoadClients(&error);
  colleagues_ = service_->LoadColleagues(&error);
  groups_ = service_->LoadGroups(&error);

  const auto first_day = QDate(current_month_.year(), current_month_.month(), 1);
  const auto grid_start = first_day.addDays(-(first_day.dayOfWeek() - 1));
  const auto range_start = QDateTime(grid_start, QTime(0, 0));
  const auto range_end = QDateTime(grid_start.addDays(42), QTime(0, 0));
  occurrences_by_date_.clear();
  for (const auto& event : events_) {
    if (kind_filter_->currentIndex() == 1 &&
        event.document.kind != document::CalendarEventKind::kWork) {
      continue;
    }
    if (kind_filter_->currentIndex() == 2 &&
        event.document.kind != document::CalendarEventKind::kPersonal) {
      continue;
    }
    for (auto& occurrence :
         cppwiki::calendar::ExpandOccurrences(event.id, event.document, range_start, range_end)) {
      occurrences_by_date_[occurrence.start.date()].push_back(std::move(occurrence));
    }
  }
  for (auto& [date, occurrences] : occurrences_by_date_) {
    std::sort(occurrences.begin(), occurrences.end(),
              [](const auto& left, const auto& right) { return left.start < right.start; });
  }

  month_label_->setText(current_month_.toString(QStringLiteral("MMMM yyyy")));
  for (int row = 0; row < 6; ++row) {
    for (int column = 0; column < 7; ++column) {
      const auto date = grid_start.addDays(row * 7 + column);
      const auto found = occurrences_by_date_.find(date);
      QString text = QString::number(date.day());
      if (found != occurrences_by_date_.end()) {
        std::size_t shown = 0;
        for (const auto& occurrence : found->second) {
          if (shown >= 4) {
            break;
          }
          text += QStringLiteral("\n") + FormatTime(occurrence) + QStringLiteral(" ") +
                  QStr(occurrence.event.title);
          ++shown;
        }
        if (found->second.size() > shown) {
          text += QStringLiteral("\n+%1 more").arg(found->second.size() - shown);
        }
      }
      auto* item = new QTableWidgetItem(text);
      item->setData(Qt::UserRole, date.toString(Qt::ISODate));
      item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
      if (date.month() != current_month_.month()) {
        item->setForeground(palette().color(QPalette::Disabled, QPalette::Text));
      }
      grid_->setItem(row, column, item);
    }
  }
  if (!error.empty()) {
    status_label_->setText(QStr(error));
  } else {
    status_label_->setText(
        QStringLiteral("%1 event document(s), %2 client(s), %3 colleague(s), %4 group(s)")
            .arg(events_.size())
            .arg(clients_.size())
            .arg(colleagues_.size())
            .arg(groups_.size()));
  }
  UpdateSelectedDate();
}

void CalendarView::SelectDate(const QDate& date) {
  selected_date_ = date;
  UpdateSelectedDate();
}

void CalendarView::UpdateSelectedDate() {
  selected_date_label_->setText(selected_date_.toString(QStringLiteral("dddd, d MMMM yyyy")));
  event_list_->clear();
  selected_occurrences_.clear();
  const auto found = occurrences_by_date_.find(selected_date_);
  if (found != occurrences_by_date_.end()) {
    for (const auto& occurrence : found->second) {
      selected_occurrences_.push_back(occurrence);
      const auto summary = ParticipantSummary(occurrence);
      const auto kind_label = occurrence.event.kind == document::CalendarEventKind::kWork
                                  ? QStringLiteral("Work")
                                  : QStringLiteral("Personal");
      auto* item = new QListWidgetItem(
          QStringLiteral("[%1] %2  %3")
              .arg(kind_label, FormatTime(occurrence), QStr(occurrence.event.title)) +
          (summary.isEmpty() ? QString() : QStringLiteral("\n") + summary));
      item->setToolTip(summary);
      event_list_->addItem(item);
    }
  }
}

auto CalendarView::SelectedOccurrence() const -> const cppwiki::calendar::CalendarOccurrence* {
  const auto row = event_list_->currentRow();
  if (row < 0 || static_cast<std::size_t>(row) >= selected_occurrences_.size()) {
    return nullptr;
  }
  return &selected_occurrences_[static_cast<std::size_t>(row)];
}

auto CalendarView::ParticipantSummary(const cppwiki::calendar::CalendarOccurrence& occurrence) const
    -> QString {
  QStringList parts;
  for (const auto& participant : occurrence.event.participants) {
    QString name;
    if (participant.type == document::CalendarParticipantType::kClient) {
      const auto found =
          std::find_if(clients_.begin(), clients_.end(),
                       [&participant](const auto& entry) { return entry.id == participant.id; });
      name = found == clients_.end() ? QStr(participant.id) : QStr(found->document.name);
    } else if (participant.type == document::CalendarParticipantType::kColleague) {
      const auto found =
          std::find_if(colleagues_.begin(), colleagues_.end(),
                       [&participant](const auto& entry) { return entry.id == participant.id; });
      name = found == colleagues_.end() ? QStr(participant.id) : QStr(found->document.name);
    } else {
      const auto found =
          std::find_if(groups_.begin(), groups_.end(),
                       [&participant](const auto& entry) { return entry.id == participant.id; });
      name = found == groups_.end() ? QStr(participant.id) : QStr(found->document.name);
      if (found != groups_.end()) {
        QStringList members;
        for (const auto& member_id : found->document.member_ids) {
          const auto member =
              std::find_if(colleagues_.begin(), colleagues_.end(),
                           [&member_id](const auto& entry) { return entry.id == member_id; });
          members << (member == colleagues_.end() ? QStr(member_id) : QStr(member->document.name));
        }
        if (!members.isEmpty()) {
          name += QStringLiteral(" (") + members.join(QStringLiteral(", ")) + QStringLiteral(")");
        }
      }
    }
    parts << name;
  }
  return parts.join(QStringLiteral(", "));
}

auto CalendarView::ChooseScope(const QString& title)
    -> std::optional<cppwiki::calendar::EventEditScope> {
  QMessageBox box(this);
  box.setWindowTitle(title);
  box.setText(QStringLiteral("This event is part of a repeating series. What should change?"));
  auto* this_event = box.addButton(QStringLiteral("This event"), QMessageBox::AcceptRole);
  auto* this_and_future = box.addButton(QStringLiteral("This and future"), QMessageBox::AcceptRole);
  auto* whole = box.addButton(QStringLiteral("Whole series"), QMessageBox::AcceptRole);
  box.addButton(QStringLiteral("Cancel"), QMessageBox::RejectRole);
  box.exec();
  if (box.clickedButton() == this_event) {
    return cppwiki::calendar::EventEditScope::kThisOccurrence;
  }
  if (box.clickedButton() == this_and_future) {
    return cppwiki::calendar::EventEditScope::kThisAndFuture;
  }
  if (box.clickedButton() == whole) {
    return cppwiki::calendar::EventEditScope::kWholeSeries;
  }
  return std::nullopt;
}

void CalendarView::NewEvent() {
  document::CalendarEventDocument event;
  event.kind = document::CalendarEventKind::kWork;
  event.start = cppwiki::calendar::FormatCalendarDateTime(QDateTime(selected_date_, QTime(9, 0)));
  event.end = cppwiki::calendar::FormatCalendarDateTime(QDateTime(selected_date_, QTime(10, 0)));
  event.timezone = SystemTimezone();
  CalendarEventDialog dialog(event, clients_, colleagues_, groups_, true, this);
  if (dialog.exec() != QDialog::Accepted) {
    return;
  }
  std::string error;
  if (!service_->CreateEvent(dialog.Event(), &error)) {
    QMessageBox::warning(this, QStringLiteral("Calendar event"), QStr(error));
  }
  Refresh();
}

void CalendarView::EditSelectedEvent() {
  const auto* occurrence = SelectedOccurrence();
  if (occurrence == nullptr) {
    return;
  }
  auto scope = cppwiki::calendar::EventEditScope::kWholeSeries;
  if (occurrence->event.recurrence.frequency != document::CalendarRecurrenceFrequency::kNone) {
    const auto chosen = ChooseScope(QStringLiteral("Edit repeating event"));
    if (!chosen) {
      return;
    }
    scope = *chosen;
  }
  auto event = occurrence->event;
  if (scope != cppwiki::calendar::EventEditScope::kWholeSeries) {
    event.start = cppwiki::calendar::FormatCalendarDateTime(occurrence->start);
    event.end = cppwiki::calendar::FormatCalendarDateTime(occurrence->end);
  }
  CalendarEventDialog dialog(event, clients_, colleagues_, groups_,
                             scope != cppwiki::calendar::EventEditScope::kThisOccurrence, this);
  if (dialog.exec() != QDialog::Accepted) {
    return;
  }
  std::string error;
  if (!service_->UpdateEvent(occurrence->document_id, dialog.Event(), scope,
                             occurrence->occurrence_start, &error)) {
    QMessageBox::warning(this, QStringLiteral("Calendar event"), QStr(error));
  }
  Refresh();
}

void CalendarView::DeleteSelectedEvent() {
  const auto* occurrence = SelectedOccurrence();
  if (occurrence == nullptr) {
    return;
  }
  auto scope = cppwiki::calendar::EventEditScope::kWholeSeries;
  if (occurrence->event.recurrence.frequency != document::CalendarRecurrenceFrequency::kNone) {
    const auto chosen = ChooseScope(QStringLiteral("Delete repeating event"));
    if (!chosen) {
      return;
    }
    scope = *chosen;
  }
  if (QMessageBox::question(this, QStringLiteral("Delete event"),
                            QStringLiteral("Move the selected event to trash?")) !=
      QMessageBox::Yes) {
    return;
  }
  std::string error;
  if (!service_->DeleteEvent(occurrence->document_id, scope, occurrence->occurrence_start,
                             &error)) {
    QMessageBox::warning(this, QStringLiteral("Calendar event"), QStr(error));
  }
  Refresh();
}

void CalendarView::ManageContacts() {
  ContactManagerDialog dialog(*service_, this);
  dialog.exec();
  Refresh();
}

}  // namespace cppwiki::plugins::calendar
