#include "gui/meeting/meeting_record_editor.h"

#include <QApplication>
#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QTextBrowser>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

#include "document/meeting_document_schema.h"

namespace {

namespace document = cppwiki::document;
namespace gui = cppwiki::gui;

void Require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

auto MakeMeetingJson() -> QByteArray {
  document::MeetingDocument meeting;
  meeting.title = "Weekly sync";
  meeting.call_id = "call-1";
  meeting.state = document::MeetingLifecycleState::kCompleted;
  meeting.started_at = "2026-12-18T10:00:00.000Z";
  meeting.ended_at = std::string("2026-12-18T10:05:00.000Z");
  meeting.summary = QJsonObject{
      {QStringLiteral("format"), 2},
      {QStringLiteral("overview"),
       QJsonObject{
           {QStringLiteral("text"), QStringLiteral("The team agreed on the plan.")},
           {QStringLiteral("evidence_ids"), QJsonArray{QStringLiteral("e-1")}},
       }},
      {QStringLiteral("key_points"),
       QJsonArray{QJsonObject{
           {QStringLiteral("text"), QStringLiteral("Ship the report")},
           {QStringLiteral("evidence_ids"), QJsonArray{QStringLiteral("e-1")}},
       }}},
      {QStringLiteral("tasks"), QJsonArray{}},
      {QStringLiteral("open_questions"), QJsonArray{}},
  };
  meeting.phrases = {
      document::MeetingTranscriptPhrase{.evidence_id = "e-1",
                                        .track_id = "host#1",
                                        .role = document::MeetingTrackRole::kHost,
                                        .speaker_name = "Dana",
                                        .start_ms = 1000,
                                        .end_ms = 2500,
                                        .text = "hello team"},
      document::MeetingTranscriptPhrase{.evidence_id = "e-2",
                                        .track_id = "alice#2",
                                        .role = document::MeetingTrackRole::kParticipant,
                                        .speaker_name = "Alice",
                                        .start_ms = 3000,
                                        .end_ms = 4000,
                                        .text = "hi Dana"},
  };
  document::SortMeetingPhrases(&meeting.phrases);
  return document::SerializeMeetingDocument(meeting);
}

void TestMeetingRecordEditorRendersAndRoundTripsSnapshot() {
  const auto json = MakeMeetingJson();
  gui::MeetingRecordEditor editor;
  editor.Load(json);

  auto* title = editor.Widget()->findChild<QLabel*>(QStringLiteral("meeting-record-title"));
  auto* metadata = editor.Widget()->findChild<QLabel*>(QStringLiteral("meeting-record-metadata"));
  auto* transcript =
      editor.Widget()->findChild<QTextBrowser*>(QStringLiteral("meeting-record-transcript"));
  auto* summary =
      editor.Widget()->findChild<QTextBrowser*>(QStringLiteral("meeting-record-summary"));
  Require(title != nullptr && metadata != nullptr && transcript != nullptr && summary != nullptr,
          "the meeting editor should provide its display widgets");
  Require(title->text() == QStringLiteral("Weekly sync"), "the meeting title should be displayed");
  Require(metadata->text().contains(QStringLiteral("State: completed")) &&
              metadata->text().contains(QStringLiteral("Source call: call-1")) &&
              metadata->text().contains(QStringLiteral("Participants: Dana, Alice")),
          "the meeting metadata should be displayed");
  Require(transcript->toPlainText().contains(QStringLiteral("Dana: hello team")) &&
              transcript->toPlainText().contains(QStringLiteral("Alice: hi Dana")),
          "the transcript should be displayed in order");
  Require(!summary->isHidden() &&
              summary->toPlainText().contains(QStringLiteral("The team agreed on the plan.")) &&
              summary->toPlainText().contains(QStringLiteral("Ship the report")),
          "the stored summary should be displayed");
  Require(editor.Snapshot() == json, "the editor should preserve the raw snapshot");

  gui::MeetingRecordEditor invalid_editor;
  invalid_editor.Load(QByteArray("{}"));
  auto* invalid_metadata =
      invalid_editor.Widget()->findChild<QLabel*>(QStringLiteral("meeting-record-metadata"));
  Require(invalid_metadata != nullptr &&
              invalid_metadata->text().contains(QStringLiteral("could not be loaded")),
          "an invalid meeting record should show a user-readable error");
}

}  // namespace

int main(int argc, char* argv[]) {
  qputenv("QT_QPA_PLATFORM", QByteArray("offscreen"));
  QApplication application(argc, argv);
  TestMeetingRecordEditorRendersAndRoundTripsSnapshot();
  std::cout << "meeting record editor tests passed\n";
  return EXIT_SUCCESS;
}
