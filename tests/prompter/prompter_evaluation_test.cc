#include <QByteArray>
#include <QDate>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QStringList>

#include <cstdlib>
#include <iostream>
#include <set>
#include <string>
#include <string_view>

#include "prompter/prompter_pipeline.h"
#include "prompter/summary_pipeline.h"

namespace {

namespace prompter = cppwiki::prompter;

void Require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

auto Texts(const QJsonArray& items) -> QStringList {
  QStringList result;
  for (const auto& item : items) {
    result.append(item.toObject().value(QStringLiteral("text")).toString());
  }
  return result;
}

auto AllEvidenceIds(const QJsonObject& summary) -> QStringList {
  QStringList result;
  const auto add = [&result](const QJsonValue& value) {
    for (const auto& id : value.toObject().value(QStringLiteral("evidence_ids")).toArray()) {
      result.append(id.toString());
    }
  };
  add(summary.value(QStringLiteral("overview")));
  for (const auto& key :
       {QStringLiteral("key_points"), QStringLiteral("tasks"), QStringLiteral("open_questions")}) {
    for (const auto& item : summary.value(key).toArray()) {
      add(item);
    }
  }
  return result;
}

void TestSummaryScenarios() {
  QFile file(QStringLiteral(CPPWIKI_PROMPTER_FIXTURE_DIR "/evaluation_scenarios.json"));
  Require(file.open(QIODevice::ReadOnly), "the evaluation fixture should open");
  const auto root = QJsonDocument::fromJson(file.readAll()).object();
  const auto scenarios = root.value(QStringLiteral("scenarios")).toArray();
  Require(!scenarios.isEmpty(), "the fixture should contain scenarios");

  int summary_scenarios = 0;
  for (const auto& scenario_value : scenarios) {
    const auto scenario = scenario_value.toObject();
    const auto name = scenario.value(QStringLiteral("name")).toString();
    const auto type = scenario.value(QStringLiteral("type")).toString();
    if (type == "summary") {
      ++summary_scenarios;
      const auto transcript = scenario.value(QStringLiteral("transcript")).toArray();
      const auto expect = scenario.value(QStringLiteral("expect")).toObject();
      std::set<QString> transcript_ids;
      for (const auto& utterance : transcript) {
        transcript_ids.insert(
            utterance.toObject().value(QStringLiteral("id")).toString());
      }
      QStringList agreements;
      for (const auto& agreement : scenario.value(QStringLiteral("agreements")).toArray()) {
        agreements.append(agreement.toString());
      }
      const auto leaf_reply = scenario.value(QStringLiteral("leaf_reply"));
      const auto overview_reply = scenario.value(QStringLiteral("overview_reply"));
      int model_calls = 0;
      prompter::Generate generate =
          [&](const QString&, const QByteArray& payload, const QByteArray&) -> QJsonValue {
        ++model_calls;
        const auto input = QJsonDocument::fromJson(payload).object();
        if (input.contains(QStringLiteral("utterances"))) {
          if (!leaf_reply.isObject()) {
            throw prompter::PipelineError("unexpected model call");
          }
          return leaf_reply;
        }
        if (!overview_reply.isObject()) {
          throw prompter::PipelineError("unexpected model call");
        }
        return overview_reply;
      };
      const auto summary = prompter::processSummary(
          transcript,
          prompter::SummaryContext{
              .callDate = QDate::fromString(scenario.value(QStringLiteral("call_date")).toString(),
                                            Qt::ISODate),
              .agreements = agreements,
          },
          generate);
      if (expect.contains(QStringLiteral("model_calls"))) {
        Require(model_calls == expect.value(QStringLiteral("model_calls")).toInt(),
                name.toStdString() + ": unexpected model call count");
      }
      if (expect.contains(QStringLiteral("overview_contains"))) {
        Require(summary.value(QStringLiteral("overview"))
                        .toObject()
                        .value(QStringLiteral("text"))
                        .toString()
                        .contains(expect.value(QStringLiteral("overview_contains")).toString()),
                name.toStdString() + ": overview should match the recorded expectation");
      }
      for (const auto& key : {QStringLiteral("key_points"), QStringLiteral("tasks"),
                              QStringLiteral("open_questions")}) {
        if (!expect.contains(key)) {
          continue;
        }
        QStringList expected;
        for (const auto& item : expect.value(key).toArray()) {
          expected.append(item.toString());
        }
        Require(Texts(summary.value(key).toArray()) == expected,
                name.toStdString() + ": " + key.toStdString() + " should match the fixture");
      }
      for (const auto& id : AllEvidenceIds(summary)) {
        Require(transcript_ids.contains(id),
                name.toStdString() + ": every citation must resolve to a recorded phrase");
      }
    } else if (type == "protocol") {
      const auto replies = scenario.value(QStringLiteral("replies")).toArray();
      int reply_index = 0;
      prompter::Generate generate =
          [&](const QString&, const QByteArray&, const QByteArray&) -> QJsonValue {
        if (reply_index >= replies.size()) {
          throw prompter::PipelineError("unexpected model call");
        }
        return replies.at(reply_index++);
      };
      const auto output = prompter::processRequest(
          scenario.value(QStringLiteral("request")).toObject(), generate);
      const auto expect = scenario.value(QStringLiteral("expect")).toObject();
      if (expect.value(QStringLiteral("events_empty")).toBool()) {
        Require(output.value(QStringLiteral("events")).toArray().isEmpty(),
                name.toStdString() + ": invalid events should not be accepted");
      }
      if (expect.value(QStringLiteral("rejected_nonempty")).toBool()) {
        Require(!output.value(QStringLiteral("rejected")).toArray().isEmpty(),
                name.toStdString() + ": invalid events should be reported as rejected");
      }
    }
  }
  Require(summary_scenarios >= 3, "the scenario set should cover summary, no-data and filtering");
}

}  // namespace

int main() {
  TestSummaryScenarios();
  std::cout << "prompter evaluation tests passed\n";
  return EXIT_SUCCESS;
}
