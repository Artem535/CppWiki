#ifndef CPPWIKI_SRC_PLUGINS_MAIL_MAIL_WEB_BRIDGE_H_
#define CPPWIKI_SRC_PLUGINS_MAIL_MAIL_WEB_BRIDGE_H_

#include <QObject>
#include <QString>
#include <string>
#include <vector>

#include "plugins/api/services.h"

namespace cppwiki::plugins::mail {

// QWebChannel bridge for the Mail web UI. It owns no presentation state; every method reads the
// current documents/outbox (or performs one explicit action) and returns a compact JSON object.
// The React page re-fetches getState() after mutations.
class MailWebBridge final : public QObject {
  Q_OBJECT

 public:
  MailWebBridge(IDocumentAccess& documents, IPluginSettings& settings, IPluginStorage& storage,
                ICredentials& credentials, std::vector<std::string> ews_allowed_hosts,
                QObject* parent = nullptr);

  Q_INVOKABLE QString getState();
  Q_INVOKABLE QString buildInvitation(const QString& event_id);
  Q_INVOKABLE QString queueInvitation(const QString& event_id);
  Q_INVOKABLE QString previewOutbox(const QString& entry_id);
  Q_INVOKABLE QString deleteOutbox(const QString& entry_id);
  Q_INVOKABLE QString copyText(const QString& text);
  Q_INVOKABLE QString saveText(const QString& text, const QString& default_file_name);
  Q_INVOKABLE void sendQueued(const QString& request_id);
  Q_INVOKABLE void syncCalendar(const QString& request_id);

 signals:
  // Long-running EWS work runs on the thread pool; the page receives one result when it finishes.
  void operationFinished(const QString& request_id, const QString& result_json);

 private:
  IDocumentAccess& documents_;
  IPluginSettings& settings_;
  IPluginStorage& storage_;
  ICredentials& credentials_;
  std::vector<std::string> ews_allowed_hosts_;
};

}  // namespace cppwiki::plugins::mail

#endif  // CPPWIKI_SRC_PLUGINS_MAIL_MAIL_WEB_BRIDGE_H_
