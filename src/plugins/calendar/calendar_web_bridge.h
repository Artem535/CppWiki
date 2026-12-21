#ifndef CPPWIKI_SRC_PLUGINS_CALENDAR_CALENDAR_WEB_BRIDGE_H_
#define CPPWIKI_SRC_PLUGINS_CALENDAR_CALENDAR_WEB_BRIDGE_H_

#include <QDate>
#include <QObject>
#include <QString>
#include <memory>
#include <string>

#include "calendar/calendar_service.h"
#include "plugins/api/services.h"

namespace cppwiki::plugins::calendar {

// QWebChannel bridge for the Calendar web UI. The domain logic stays in CalendarService; this
// bridge keeps the current month/selection/filter and returns JSON state + mutation results.
class CalendarWebBridge final : public QObject {
  Q_OBJECT

 public:
  CalendarWebBridge(IDocumentAccess& documents, IPluginSettings& settings,
                    QObject* parent = nullptr);
  ~CalendarWebBridge() override;

  Q_INVOKABLE QString getState();
  Q_INVOKABLE QString setMonth(int year, int month);
  Q_INVOKABLE QString selectDate(const QString& date);
  Q_INVOKABLE QString setKindFilter(const QString& filter);
  Q_INVOKABLE QString goToToday();
  Q_INVOKABLE QString newEvent();
  Q_INVOKABLE QString getEventForEdit(const QString& id, const QString& occurrence_start,
                                      const QString& scope);
  Q_INVOKABLE QString createEvent(const QString& event_json);
  Q_INVOKABLE QString updateEvent(const QString& id, const QString& event_json,
                                  const QString& scope, const QString& occurrence_start);
  Q_INVOKABLE QString deleteEvent(const QString& id, const QString& scope,
                                  const QString& occurrence_start);
  Q_INVOKABLE QString createClient(const QString& client_json);
  Q_INVOKABLE QString updateClient(const QString& id, const QString& client_json);
  Q_INVOKABLE QString deleteClient(const QString& id);
  Q_INVOKABLE QString createColleague(const QString& colleague_json);
  Q_INVOKABLE QString updateColleague(const QString& id, const QString& colleague_json);
  Q_INVOKABLE QString deleteColleague(const QString& id);
  Q_INVOKABLE QString createGroup(const QString& group_json);
  Q_INVOKABLE QString updateGroup(const QString& id, const QString& group_json);
  Q_INVOKABLE QString deleteGroup(const QString& id);

 private:
  IDocumentAccess& documents_;
  IPluginSettings& settings_;
  std::unique_ptr<::cppwiki::calendar::CalendarService> service_;
  QDate current_month_;
  QDate selected_date_;
  std::string kind_filter_ = "all";
};

}  // namespace cppwiki::plugins::calendar

#endif  // CPPWIKI_SRC_PLUGINS_CALENDAR_CALENDAR_WEB_BRIDGE_H_
