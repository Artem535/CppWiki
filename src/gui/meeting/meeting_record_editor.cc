#include "gui/meeting/meeting_record_editor.h"

#include <QFont>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QLabel>
#include <QStringList>
#include <QTextBrowser>
#include <QVBoxLayout>
#include <QWidget>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

#include "document/meeting_document_schema.h"

namespace cppwiki::gui {
namespace {

auto FormatTime(std::int64_t milliseconds) -> QString {
  const auto seconds = milliseconds / 1000;
  return QStringLiteral("%1:%2")
      .arg(seconds / 60, 2, 10, QLatin1Char('0'))
      .arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

}  // namespace

MeetingRecordEditor::MeetingRecordEditor(QWidget* parent) {
  widget_ = new QWidget(parent);
  auto* layout = new QVBoxLayout(widget_);
  layout->setContentsMargins(24, 24, 24, 24);
  layout->setSpacing(10);

  title_label_ = new QLabel(widget_);
  title_label_->setObjectName(QStringLiteral("meeting-record-title"));
  title_label_->setTextFormat(Qt::PlainText);
  QFont title_font = title_label_->font();
  title_font.setPointSizeF(title_font.pointSizeF() * 1.5);
  title_font.setBold(true);
  title_label_->setFont(title_font);
  layout->addWidget(title_label_);

  metadata_label_ = new QLabel(widget_);
  metadata_label_->setObjectName(QStringLiteral("meeting-record-metadata"));
  metadata_label_->setTextFormat(Qt::PlainText);
  metadata_label_->setWordWrap(true);
  layout->addWidget(metadata_label_);

  summary_view_ = new QTextBrowser(widget_);
  summary_view_->setObjectName(QStringLiteral("meeting-record-summary"));
  summary_view_->setReadOnly(true);
  summary_view_->setOpenLinks(false);
  summary_view_->hide();
  layout->addWidget(summary_view_);

  transcript_view_ = new QTextBrowser(widget_);
  transcript_view_->setObjectName(QStringLiteral("meeting-record-transcript"));
  transcript_view_->setReadOnly(true);
  transcript_view_->setOpenLinks(false);
  layout->addWidget(transcript_view_, 1);
}

MeetingRecordEditor::~MeetingRecordEditor() = default;

auto MeetingRecordEditor::Widget() const -> QWidget* {
  return widget_;
}

void MeetingRecordEditor::Load(const QByteArray& raw_snapshot_json) {
  raw_snapshot_json_ = raw_snapshot_json;
  document::MeetingDocument meeting;
  std::string error;
  if (!document::ParseMeetingDocument(
          std::string_view(raw_snapshot_json.constData(),
                           static_cast<std::size_t>(raw_snapshot_json.size())),
          &meeting, &error)) {
    title_label_->setText(QStringLiteral("Meeting record"));
    metadata_label_->setText(QStringLiteral("This meeting record could not be loaded: %1")
                                 .arg(QString::fromStdString(error)));
    transcript_view_->clear();
    summary_view_->clear();
    summary_view_->hide();
    return;
  }

  title_label_->setText(QString::fromStdString(meeting.title));
  QStringList metadata;
  metadata << QStringLiteral("State: %1")
                  .arg(QString::fromUtf8(
                      document::ToString(meeting.state).data(),
                      static_cast<qsizetype>(document::ToString(meeting.state).size())));
  metadata << QStringLiteral("Started: %1").arg(QString::fromStdString(meeting.started_at));
  if (meeting.ended_at) {
    metadata << QStringLiteral("Ended: %1").arg(QString::fromStdString(*meeting.ended_at));
  }
  metadata << QStringLiteral("Source call: %1").arg(QString::fromStdString(meeting.call_id));
  if (meeting.error) {
    metadata << QStringLiteral("Error: %1").arg(QString::fromStdString(*meeting.error));
  }
  const auto participants = document::MeetingParticipantNames(meeting);
  if (!participants.empty()) {
    QStringList names;
    names.reserve(static_cast<qsizetype>(participants.size()));
    for (const auto& name : participants) {
      names << QString::fromStdString(name);
    }
    metadata << QStringLiteral("Participants: %1").arg(names.join(QStringLiteral(", ")));
  }
  metadata_label_->setText(metadata.join(QStringLiteral("\n")));

  if (meeting.summary) {
    QStringList summary_lines;
    const auto item_text = [](const QJsonValue& value) {
      return value.toObject().value(QStringLiteral("text")).toString();
    };
    const auto item_line = [&item_text](const QString& label, const QJsonValue& value) {
      const auto ids = value.toObject().value(QStringLiteral("evidence_ids")).toArray();
      QStringList evidence;
      for (const auto& id : ids) {
        evidence.append(id.toString());
      }
      return QStringLiteral("%1: %2 [%3]")
          .arg(label, item_text(value), evidence.join(QStringLiteral(", ")));
    };
    const auto overview = meeting.summary->value(QStringLiteral("overview"));
    if (!overview.toObject().value(QStringLiteral("text")).toString().trimmed().isEmpty()) {
      summary_lines << item_line(QStringLiteral("Overview"), overview);
    }
    for (const auto& point : meeting.summary->value(QStringLiteral("key_points")).toArray()) {
      summary_lines << item_line(QStringLiteral("Key point"), point);
    }
    for (const auto& task : meeting.summary->value(QStringLiteral("tasks")).toArray()) {
      summary_lines << item_line(QStringLiteral("Task"), task);
    }
    for (const auto& question :
         meeting.summary->value(QStringLiteral("open_questions")).toArray()) {
      summary_lines << item_line(QStringLiteral("Open question"), question);
    }
    if (summary_lines.isEmpty()) {
      summary_lines << QStringLiteral("Summary: not enough data");
    }
    summary_view_->setPlainText(summary_lines.join(QStringLiteral("\n")));
    summary_view_->show();
  } else {
    summary_view_->clear();
    summary_view_->hide();
  }

  QStringList lines;
  lines.reserve(static_cast<qsizetype>(meeting.phrases.size()));
  for (const auto& phrase : meeting.phrases) {
    lines << QStringLiteral("[%1-%2] %3: %4")
                 .arg(FormatTime(phrase.start_ms), FormatTime(phrase.end_ms),
                      QString::fromStdString(phrase.speaker_name),
                      QString::fromStdString(phrase.text));
  }
  transcript_view_->setPlainText(lines.join(QStringLiteral("\n")));
}

auto MeetingRecordEditor::Snapshot() const -> QByteArray {
  return raw_snapshot_json_;
}

void MeetingRecordEditor::SetEditedHandler(std::function<void()> handler) {
  edited_handler_ = std::move(handler);
}

}  // namespace cppwiki::gui
