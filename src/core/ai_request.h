#ifndef CPPWIKI_SRC_CORE_AI_REQUEST_H_
#define CPPWIKI_SRC_CORE_AI_REQUEST_H_

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QString>

#include "core/constants.h"
#include "core/qt_string.h"

namespace cppwiki::ai {

// Inputs for one local-key (serverless) chat-completion request, see
// QEditorBridge::StartLocalKeyAiRequest() and the ADR-012 local-key addendum.
struct LocalAiChatRequestOptions final {
  QString prompt;
  QString context_text;
  QString mode;
  QString tool_name;
  QString tool_schema_json;
  QString model;
  // DeepSeek enables thinking mode by default; `{"thinking": {"type":
  // "disabled"}}` turns it off (https://api-docs.deepseek.com/guides/thinking_mode/).
  // Only sent when explicitly requested so providers that reject unknown request
  // fields keep working with the option off.
  bool disable_thinking = false;
};

// Builds the JSON body for an OpenAI-compatible /chat/completions request from
// the local-key path. Kept as a pure function (no network/keychain) so the
// request shape, including the thinking toggle, can be unit-tested.
[[nodiscard]] inline auto BuildLocalAiChatRequestBody(const LocalAiChatRequestOptions& options)
    -> QJsonObject {
  QJsonObject body;
  body.insert(QStringLiteral("model"), options.model.trimmed().isEmpty()
                                           ? ToQString(constants::kAiDefaultModel)
                                           : options.model.trimmed());
  if (options.disable_thinking) {
    QJsonObject thinking;
    thinking.insert(QStringLiteral("type"), QStringLiteral("disabled"));
    body.insert(QStringLiteral("thinking"), thinking);
  }

  QJsonArray messages;
  QJsonObject message;
  message.insert(QStringLiteral("role"), QStringLiteral("user"));
  message.insert(QStringLiteral("content"), options.mode + QStringLiteral(": ") +
                                                options.context_text + QStringLiteral("\n\n") +
                                                options.prompt);
  messages.append(message);
  body.insert(QStringLiteral("messages"), messages);

  if (!options.tool_name.isEmpty() && !options.tool_schema_json.isEmpty()) {
    // Build an OpenAI-compatible tool-calling request instead of a plain
    // completion: the provider must reply with structured arguments matching
    // `tool_schema_json` rather than prose (see issue #65 — xl-ai ignores plain
    // text responses entirely).
    QJsonParseError schema_parse_error{};
    const auto schema_document =
        QJsonDocument::fromJson(options.tool_schema_json.toUtf8(), &schema_parse_error);

    QJsonObject function_def;
    function_def.insert(QStringLiteral("name"), options.tool_name);
    function_def.insert(QStringLiteral("parameters"),
                        schema_parse_error.error == QJsonParseError::NoError
                            ? schema_document.object()
                            : QJsonObject{});

    QJsonObject tool_def;
    tool_def.insert(QStringLiteral("type"), QStringLiteral("function"));
    tool_def.insert(QStringLiteral("function"), function_def);
    body.insert(QStringLiteral("tools"), QJsonArray{tool_def});

    QJsonObject tool_choice_function;
    tool_choice_function.insert(QStringLiteral("name"), options.tool_name);
    QJsonObject tool_choice;
    tool_choice.insert(QStringLiteral("type"), QStringLiteral("function"));
    tool_choice.insert(QStringLiteral("function"), tool_choice_function);
    body.insert(QStringLiteral("tool_choice"), tool_choice);
  }

  return body;
}

}  // namespace cppwiki::ai

#endif  // CPPWIKI_SRC_CORE_AI_REQUEST_H_
