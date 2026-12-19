#include "plugins/calendar/calendar_document_viewer.h"

#include <QStringList>
#include <QTextBrowser>
#include <QVBoxLayout>
#include <QWidget>
#include <string>
#include <string_view>
#include <utility>

#include "document/calendar_entities_schema.h"
#include "document/document_kind_registry.h"

namespace cppwiki::plugins::calendar {
namespace {

auto QStr(std::string_view value) -> QString {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

auto RenderEvent(const QByteArray& raw) -> QString {
  document::CalendarEventDocument event;
  if (!document::ParseCalendarEventDocument(
          std::string_view(raw.constData(), static_cast<std::size_t>(raw.size())), &event,
          nullptr)) {
    return QStringLiteral("This calendar event could not be loaded.");
  }
  QStringList lines;
  lines << QStringLiteral("Title: %1").arg(QStr(event.title));
  lines << QStringLiteral("Type: %1")
               .arg(QString::fromUtf8(
                   document::ToString(event.kind).data(),
                   static_cast<qsizetype>(document::ToString(event.kind).size())));
  lines << QStringLiteral("Start: %1").arg(QStr(event.start));
  lines << QStringLiteral("End: %1").arg(QStr(event.end));
  if (!event.timezone.empty()) {
    lines << QStringLiteral("Time zone: %1").arg(QStr(event.timezone));
  }
  if (!event.description.empty()) {
    lines << QString();
    lines << QStr(event.description);
  }
  lines << QString();
  lines << QStringLiteral("Repeats: %1; every %2; until %3")
               .arg(QString::fromUtf8(
                   document::ToString(event.recurrence.frequency).data(),
                   static_cast<qsizetype>(document::ToString(event.recurrence.frequency).size())))
               .arg(event.recurrence.interval)
               .arg(event.recurrence.until.empty() ? QStringLiteral("—")
                                                   : QStr(event.recurrence.until));
  if (!event.participants.empty()) {
    QStringList participants;
    for (const auto& participant : event.participants) {
      participants << QStringLiteral("%1:%2")
                          .arg(QStr(document::ToString(participant.type)))
                          .arg(QStr(participant.id));
    }
    lines << QStringLiteral("Participants: %1").arg(participants.join(QStringLiteral(", ")));
  }
  lines << QString();
  lines << QStringLiteral("Managed by the Calendar plugin; edit it from the calendar view.");
  return lines.join(QStringLiteral("\n"));
}

auto RenderClient(const QByteArray& raw) -> QString {
  document::ClientProfileDocument client;
  if (!document::ParseClientProfileDocument(
          std::string_view(raw.constData(), static_cast<std::size_t>(raw.size())), &client,
          nullptr)) {
    return QStringLiteral("This client profile could not be loaded.");
  }
  QStringList lines;
  lines << QStringLiteral("Name: %1").arg(QStr(client.name));
  lines << QStringLiteral("Email: %1").arg(QStr(client.email));
  lines << QStringLiteral("Phone: %1").arg(QStr(client.phone));
  lines << QStringLiteral("City: %1").arg(QStr(client.city));
  lines << QStringLiteral("Country: %1").arg(QStr(client.country));
  lines << QStringLiteral("Time zone: %1").arg(QStr(client.timezone));
  lines << QStringLiteral("Birthday: %1").arg(QStr(client.birthday));
  lines << QStringLiteral("Active: %1")
               .arg(client.active ? QStringLiteral("yes") : QStringLiteral("no"));
  if (!client.notes.empty()) {
    lines << QString();
    lines << QStr(client.notes);
  }
  lines << QString();
  lines << QStringLiteral("Managed by the Calendar plugin; edit it from the calendar view.");
  return lines.join(QStringLiteral("\n"));
}

auto RenderColleague(const QByteArray& raw) -> QString {
  document::ColleagueProfileDocument colleague;
  if (!document::ParseColleagueProfileDocument(
          std::string_view(raw.constData(), static_cast<std::size_t>(raw.size())), &colleague,
          nullptr)) {
    return QStringLiteral("This colleague profile could not be loaded.");
  }
  QStringList lines;
  lines << QStringLiteral("Name: %1").arg(QStr(colleague.name));
  lines << QStringLiteral("Email: %1").arg(QStr(colleague.email));
  lines << QStringLiteral("Phone: %1").arg(QStr(colleague.phone));
  if (!colleague.notes.empty()) {
    lines << QString();
    lines << QStr(colleague.notes);
  }
  lines << QString();
  lines << QStringLiteral("Managed by the Calendar plugin; edit it from the calendar view.");
  return lines.join(QStringLiteral("\n"));
}

auto RenderGroup(const QByteArray& raw) -> QString {
  document::ColleagueGroupDocument group;
  if (!document::ParseColleagueGroupDocument(
          std::string_view(raw.constData(), static_cast<std::size_t>(raw.size())), &group,
          nullptr)) {
    return QStringLiteral("This colleague group could not be loaded.");
  }
  QStringList lines;
  lines << QStringLiteral("Name: %1").arg(QStr(group.name));
  lines << QStringLiteral("Colleague ids: %1")
               .arg(group.member_ids.empty() ? QStringLiteral("—") : QStr([&group] {
                 std::string joined;
                 for (const auto& id : group.member_ids) {
                   if (!joined.empty()) {
                     joined += ", ";
                   }
                   joined += id;
                 }
                 return joined;
               }()));
  lines << QString();
  lines << QStringLiteral("Managed by the Calendar plugin; edit it from the calendar view.");
  return lines.join(QStringLiteral("\n"));
}

}  // namespace

CalendarDocumentViewer::CalendarDocumentViewer(std::string kind, QWidget* parent)
    : kind_(std::move(kind)) {
  widget_ = new QWidget(parent);
  auto* layout = new QVBoxLayout(widget_);
  layout->setContentsMargins(16, 16, 16, 16);
  view_ = new QTextBrowser(widget_);
  view_->setObjectName(QStringLiteral("calendarDocumentViewer"));
  view_->setOpenLinks(false);
  layout->addWidget(view_);
}

CalendarDocumentViewer::~CalendarDocumentViewer() = default;

auto CalendarDocumentViewer::Widget() const -> QWidget* {
  return widget_;
}

void CalendarDocumentViewer::Load(const QByteArray& raw_snapshot_json) {
  raw_snapshot_json_ = raw_snapshot_json;
  QString text;
  if (kind_ == document::DocumentKind::kCalendarEvent.key()) {
    text = RenderEvent(raw_snapshot_json);
  } else if (kind_ == document::DocumentKind::kClientProfile.key()) {
    text = RenderClient(raw_snapshot_json);
  } else if (kind_ == document::DocumentKind::kColleagueProfile.key()) {
    text = RenderColleague(raw_snapshot_json);
  } else if (kind_ == document::DocumentKind::kColleagueGroup.key()) {
    text = RenderGroup(raw_snapshot_json);
  } else {
    text = QStringLiteral("Unsupported calendar document kind.");
  }
  view_->setPlainText(text);
}

auto CalendarDocumentViewer::Snapshot() const -> QByteArray {
  return raw_snapshot_json_;
}

void CalendarDocumentViewer::SetEditedHandler(std::function<void()> handler) {
  edited_handler_ = std::move(handler);
}

void RegisterCalendarDocumentEditors() {
  auto& registry = document::DocumentKindRegistry::Default();
  for (const auto& kind :
       {document::DocumentKind::kCalendarEvent, document::DocumentKind::kClientProfile,
        document::DocumentKind::kColleagueProfile, document::DocumentKind::kColleagueGroup}) {
    registry.AttachEditorFactory(
        kind,
        [kind_key = kind.key()](QWidget* parent) -> std::unique_ptr<document::DocumentKindEditor> {
          return std::make_unique<CalendarDocumentViewer>(std::string(kind_key), parent);
        });
  }
}

}  // namespace cppwiki::plugins::calendar
