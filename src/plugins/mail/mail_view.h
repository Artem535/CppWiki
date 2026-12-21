#ifndef CPPWIKI_SRC_PLUGINS_MAIL_MAIL_VIEW_H_
#define CPPWIKI_SRC_PLUGINS_MAIL_MAIL_VIEW_H_

#include <QWidget>
#include <cstdint>
#include <string>
#include <vector>

#include "calendar/calendar_service.h"
#include "document/calendar_entities_schema.h"
#include "mail/mail_outbox.h"
#include "plugins/api/plugin.h"

class QLabel;
class QListWidget;

namespace cppwiki::plugins::mail {

class MailView final : public QWidget {
 public:
  MailView(cppwiki::plugins::IPluginContext& context, std::vector<std::string> ews_allowed_hosts,
           QWidget* parent = nullptr);
  ~MailView() override;

 private:
  struct EventEntry {
    std::string id;
    std::int64_t content_version = 0;
    cppwiki::document::CalendarEventDocument document;
  };

  void BuildUi();
  void Reload();
  void CreateInvitation();
  void PreviewOutbox();
  void CopyOutboxIcs();
  void SaveOutboxIcs();
  void DeleteOutbox();
  void SendQueuedInvitations();
  void SyncEwsCalendar();
  [[nodiscard]] auto SelectedEvent() const -> const EventEntry*;
  [[nodiscard]] auto SelectedOutbox() const -> const cppwiki::mail::MailOutboxEntry*;
  [[nodiscard]] auto OutboxPath() const -> std::filesystem::path;
  void ShowError(const std::string& error);

  cppwiki::plugins::IPluginContext& context_;
  std::vector<std::string> ews_allowed_hosts_;
  std::vector<EventEntry> events_;
  std::vector<cppwiki::calendar::ClientProfileEntry> clients_;
  std::vector<cppwiki::calendar::ColleagueProfileEntry> colleagues_;
  std::vector<cppwiki::calendar::ColleagueGroupEntry> groups_;
  std::vector<cppwiki::mail::MailOutboxEntry> outbox_entries_;
  QListWidget* event_list_ = nullptr;
  QListWidget* outbox_list_ = nullptr;
  QLabel* status_label_ = nullptr;
};

}  // namespace cppwiki::plugins::mail

#endif  // CPPWIKI_SRC_PLUGINS_MAIL_MAIL_VIEW_H_
