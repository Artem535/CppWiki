#ifndef CPPWIKI_SRC_PLUGINS_CALENDAR_CALENDAR_DIALOGS_H_
#define CPPWIKI_SRC_PLUGINS_CALENDAR_CALENDAR_DIALOGS_H_

#include <QDialog>
#include <string>
#include <vector>

#include "calendar/calendar_service.h"
#include "document/calendar_entities_schema.h"

class QCheckBox;
class QComboBox;
class QDateEdit;
class QDateTimeEdit;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTabWidget;
class QWidget;

namespace cppwiki::plugins::calendar {

class CalendarEventDialog final : public QDialog {
 public:
  CalendarEventDialog(const document::CalendarEventDocument& event,
                      const std::vector<cppwiki::calendar::ClientProfileEntry>& clients,
                      const std::vector<cppwiki::calendar::ColleagueProfileEntry>& colleagues,
                      const std::vector<cppwiki::calendar::ColleagueGroupEntry>& groups,
                      bool allow_recurrence, QWidget* parent = nullptr);

  [[nodiscard]] auto Event() const -> const document::CalendarEventDocument&;
  void accept() override;

 private:
  [[nodiscard]] auto BuildEvent() const -> document::CalendarEventDocument;

  QLineEdit* title_edit_ = nullptr;
  QPlainTextEdit* description_edit_ = nullptr;
  QComboBox* kind_combo_ = nullptr;
  QDateTimeEdit* start_edit_ = nullptr;
  QDateTimeEdit* end_edit_ = nullptr;
  QLineEdit* timezone_edit_ = nullptr;
  QComboBox* frequency_combo_ = nullptr;
  QSpinBox* interval_spin_ = nullptr;
  std::vector<QCheckBox*> weekday_checks_;
  QCheckBox* until_check_ = nullptr;
  QDateEdit* until_date_ = nullptr;
  QListWidget* clients_list_ = nullptr;
  QListWidget* colleagues_list_ = nullptr;
  QListWidget* groups_list_ = nullptr;
  std::vector<std::string> exclusions_;
  bool all_day_ = false;
  bool allow_recurrence_ = true;
  document::CalendarEventDocument event_;
};

class ClientProfileDialog final : public QDialog {
 public:
  explicit ClientProfileDialog(const document::ClientProfileDocument& client,
                               QWidget* parent = nullptr);
  [[nodiscard]] auto Client() const -> const document::ClientProfileDocument&;
  void accept() override;

 private:
  [[nodiscard]] auto BuildClient() const -> document::ClientProfileDocument;

  QLineEdit* name_edit_ = nullptr;
  QLineEdit* email_edit_ = nullptr;
  QLineEdit* phone_edit_ = nullptr;
  QLineEdit* city_edit_ = nullptr;
  QLineEdit* country_edit_ = nullptr;
  QLineEdit* timezone_edit_ = nullptr;
  QLineEdit* birthday_edit_ = nullptr;
  QPlainTextEdit* notes_edit_ = nullptr;
  QCheckBox* active_check_ = nullptr;
  document::ClientProfileDocument client_;
};

class ColleagueProfileDialog final : public QDialog {
 public:
  explicit ColleagueProfileDialog(const document::ColleagueProfileDocument& colleague,
                                  QWidget* parent = nullptr);
  [[nodiscard]] auto Colleague() const -> const document::ColleagueProfileDocument&;
  void accept() override;

 private:
  [[nodiscard]] auto BuildColleague() const -> document::ColleagueProfileDocument;

  QLineEdit* name_edit_ = nullptr;
  QLineEdit* email_edit_ = nullptr;
  QLineEdit* phone_edit_ = nullptr;
  QPlainTextEdit* notes_edit_ = nullptr;
  document::ColleagueProfileDocument colleague_;
};

class ColleagueGroupDialog final : public QDialog {
 public:
  ColleagueGroupDialog(const document::ColleagueGroupDocument& group,
                       const std::vector<cppwiki::calendar::ColleagueProfileEntry>& colleagues,
                       QWidget* parent = nullptr);
  [[nodiscard]] auto Group() const -> const document::ColleagueGroupDocument&;
  void accept() override;

 private:
  [[nodiscard]] auto BuildGroup() const -> document::ColleagueGroupDocument;

  QLineEdit* name_edit_ = nullptr;
  QListWidget* colleagues_list_ = nullptr;
  document::ColleagueGroupDocument group_;
};

class ContactManagerDialog final : public QDialog {
 public:
  explicit ContactManagerDialog(cppwiki::calendar::CalendarService& service,
                                QWidget* parent = nullptr);

 private:
  void Reload();
  void AddClient();
  void EditClient();
  void DeleteClient();
  void AddColleague();
  void EditColleague();
  void DeleteColleague();
  void AddGroup();
  void EditGroup();
  void DeleteGroup();
  void ShowError(const std::string& error);

  cppwiki::calendar::CalendarService& service_;
  QTabWidget* tabs_ = nullptr;
  QListWidget* clients_list_ = nullptr;
  QListWidget* colleagues_list_ = nullptr;
  QListWidget* groups_list_ = nullptr;
  std::vector<cppwiki::calendar::ClientProfileEntry> clients_;
  std::vector<cppwiki::calendar::ColleagueProfileEntry> colleagues_;
  std::vector<cppwiki::calendar::ColleagueGroupEntry> groups_;
};

}  // namespace cppwiki::plugins::calendar

#endif  // CPPWIKI_SRC_PLUGINS_CALENDAR_CALENDAR_DIALOGS_H_
