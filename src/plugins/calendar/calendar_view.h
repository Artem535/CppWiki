#ifndef CPPWIKI_SRC_PLUGINS_CALENDAR_CALENDAR_VIEW_H_
#define CPPWIKI_SRC_PLUGINS_CALENDAR_CALENDAR_VIEW_H_

#include <QDate>
#include <QWidget>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "calendar/calendar_recurrence.h"
#include "calendar/calendar_service.h"
#include "plugins/api/plugin.h"

class QComboBox;
class QLabel;
class QListWidget;
class QTableWidget;

namespace cppwiki::plugins::calendar {

class CalendarView final : public QWidget {
 public:
  explicit CalendarView(cppwiki::plugins::IPluginContext& context, QWidget* parent = nullptr);
  ~CalendarView() override;

  [[nodiscard]] auto CurrentMonth() const -> QDate;

 private:
  void BuildUi();
  void Refresh();
  void SetMonth(const QDate& month);
  void SelectDate(const QDate& date);
  void UpdateSelectedDate();
  void NewEvent();
  void EditSelectedEvent();
  void DeleteSelectedEvent();
  void ManageContacts();
  [[nodiscard]] auto ChooseScope(const QString& title)
      -> std::optional<cppwiki::calendar::EventEditScope>;
  [[nodiscard]] auto SelectedOccurrence() const -> const cppwiki::calendar::CalendarOccurrence*;
  [[nodiscard]] auto ParticipantSummary(
      const cppwiki::calendar::CalendarOccurrence& occurrence) const -> QString;

  cppwiki::plugins::IPluginContext& context_;
  std::unique_ptr<cppwiki::calendar::CalendarService> service_;
  std::vector<cppwiki::calendar::CalendarEventEntry> events_;
  std::vector<cppwiki::calendar::ClientProfileEntry> clients_;
  std::vector<cppwiki::calendar::ColleagueProfileEntry> colleagues_;
  std::vector<cppwiki::calendar::ColleagueGroupEntry> groups_;
  std::map<QDate, std::vector<cppwiki::calendar::CalendarOccurrence>> occurrences_by_date_;
  std::vector<cppwiki::calendar::CalendarOccurrence> selected_occurrences_;
  QDate current_month_;
  QDate selected_date_;
  QTableWidget* grid_ = nullptr;
  QLabel* month_label_ = nullptr;
  QComboBox* kind_filter_ = nullptr;
  QLabel* selected_date_label_ = nullptr;
  QListWidget* event_list_ = nullptr;
  QLabel* status_label_ = nullptr;
};

}  // namespace cppwiki::plugins::calendar

#endif  // CPPWIKI_SRC_PLUGINS_CALENDAR_CALENDAR_VIEW_H_
