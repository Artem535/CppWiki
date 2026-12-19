#ifndef CPPWIKI_SRC_PLUGINS_CALENDAR_CALENDAR_DOCUMENT_VIEWER_H_
#define CPPWIKI_SRC_PLUGINS_CALENDAR_CALENDAR_DOCUMENT_VIEWER_H_

#include <QByteArray>
#include <functional>

#include "document/document_kind_editor.h"

class QTextBrowser;
class QWidget;

namespace cppwiki::plugins::calendar {

// Read-only viewer for calendar domain documents opened from the document tree. The calendar
// view is the editing surface; this viewer keeps those documents readable instead of sending
// raw calendar JSON to the BlockNote editor.
class CalendarDocumentViewer final : public document::DocumentKindEditor {
 public:
  explicit CalendarDocumentViewer(std::string kind, QWidget* parent = nullptr);
  ~CalendarDocumentViewer() override;

  [[nodiscard]] auto Widget() const -> QWidget* override;
  void Load(const QByteArray& raw_snapshot_json) override;
  [[nodiscard]] auto Snapshot() const -> QByteArray override;
  void SetEditedHandler(std::function<void()> handler) override;

 private:
  std::string kind_;
  QWidget* widget_ = nullptr;
  QTextBrowser* view_ = nullptr;
  QByteArray raw_snapshot_json_;
  std::function<void()> edited_handler_;
};

// Attaches the read-only viewers for calendarEvent, clientProfile, colleagueProfile and
// colleagueGroup to the default document kind registry. Application startup calls this after
// the built-in editor registration.
void RegisterCalendarDocumentEditors();

}  // namespace cppwiki::plugins::calendar

#endif  // CPPWIKI_SRC_PLUGINS_CALENDAR_CALENDAR_DOCUMENT_VIEWER_H_
