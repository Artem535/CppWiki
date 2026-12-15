#include "core/ai_request.h"

#include <spdlog/spdlog.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <cstdlib>
#include <string_view>

namespace {

auto Require(bool condition, std::string_view message) -> void {
  if (!condition) {
    spdlog::error("FAIL: {}", message);
    std::exit(EXIT_FAILURE);
  }
}

auto MakeOptions(bool disable_thinking = false) -> cppwiki::ai::LocalAiChatRequestOptions {
  cppwiki::ai::LocalAiChatRequestOptions options;
  options.prompt = QStringLiteral("improve this");
  options.context_text = QStringLiteral("context");
  options.mode = QStringLiteral("rewrite");
  options.disable_thinking = disable_thinking;
  return options;
}

auto TestDefaultBody() -> void {
  const auto body = cppwiki::ai::BuildLocalAiChatRequestBody(MakeOptions());

  Require(body.value(QStringLiteral("model")).toString() == QStringLiteral("gpt-4o-mini"),
          "empty model should fall back to the default model");
  Require(!body.contains(QStringLiteral("thinking")),
          "thinking parameter should not be sent when the option is off");
  Require(!body.contains(QStringLiteral("tools")), "no tools should be sent without a tool name");

  const auto messages = body.value(QStringLiteral("messages")).toArray();
  Require(messages.size() == 2, "a system message and a user message should be built");
  const auto system_message = messages.first().toObject();
  Require(system_message.value(QStringLiteral("role")).toString() == QStringLiteral("system"),
          "first message role should be system");
  Require(system_message.value(QStringLiteral("content")).toString() ==
              cppwiki::ToQString(cppwiki::constants::kAiSystemPromptRewrite),
          "rewrite mode should use the rewrite system prompt");
  const auto message = messages.at(1).toObject();
  Require(message.value(QStringLiteral("role")).toString() == QStringLiteral("user"),
          "second message role should be user");
  Require(message.value(QStringLiteral("content")).toString() ==
              QStringLiteral("context\n\nimprove this"),
          "user content should combine context and prompt without a mode prefix");
}

auto TestModeSystemPrompts() -> void {
  auto inline_options = MakeOptions();
  inline_options.mode = QStringLiteral("inline");
  inline_options.prompt = QStringLiteral("some preceding text");
  inline_options.context_text = QString();
  const auto inline_body = cppwiki::ai::BuildLocalAiChatRequestBody(inline_options);

  const auto inline_messages = inline_body.value(QStringLiteral("messages")).toArray();
  Require(inline_messages.size() == 2, "inline request should contain system and user messages");
  Require(inline_messages.first().toObject().value(QStringLiteral("content")).toString() ==
              cppwiki::ToQString(cppwiki::constants::kAiSystemPromptInline),
          "inline mode should use the inline system prompt");
  Require(inline_messages.at(1).toObject().value(QStringLiteral("content")).toString() ==
              QStringLiteral("some preceding text"),
          "inline user content should be the context text only");

  auto autocomplete_options = MakeOptions();
  autocomplete_options.mode = QStringLiteral("autocomplete");
  const auto autocomplete_body = cppwiki::ai::BuildLocalAiChatRequestBody(autocomplete_options);
  const auto autocomplete_messages = autocomplete_body.value(QStringLiteral("messages")).toArray();
  Require(autocomplete_messages.first().toObject().value(QStringLiteral("content")).toString() ==
              cppwiki::ToQString(cppwiki::constants::kAiSystemPromptAutocomplete),
          "autocomplete mode should use the autocomplete system prompt");
}

auto TestDisableThinking() -> void {
  auto options = MakeOptions(true);
  options.model = QStringLiteral("deepseek-chat");
  const auto body = cppwiki::ai::BuildLocalAiChatRequestBody(options);

  Require(body.value(QStringLiteral("model")).toString() == QStringLiteral("deepseek-chat"),
          "explicit model should be used");
  const auto thinking = body.value(QStringLiteral("thinking")).toObject();
  Require(thinking.value(QStringLiteral("type")).toString() == QStringLiteral("disabled"),
          "disable_thinking should send thinking.type=disabled");

  const auto enabled_body = cppwiki::ai::BuildLocalAiChatRequestBody(MakeOptions(false));
  Require(!enabled_body.contains(QStringLiteral("thinking")),
          "disable_thinking=false should not send the thinking parameter");
}

auto TestToolCallingBody() -> void {
  auto options = MakeOptions();
  options.tool_name = QStringLiteral("applyDocumentOperations");
  options.tool_schema_json = QStringLiteral(R"({"type":"object","properties":{}})");
  const auto body = cppwiki::ai::BuildLocalAiChatRequestBody(options);

  const auto tools = body.value(QStringLiteral("tools")).toArray();
  Require(tools.size() == 1, "one tool definition should be sent");
  const auto function = tools.first().toObject().value(QStringLiteral("function")).toObject();
  Require(function.value(QStringLiteral("name")).toString() ==
              QStringLiteral("applyDocumentOperations"),
          "tool function name should match");
  Require(function.value(QStringLiteral("parameters"))
                  .toObject()
                  .value(QStringLiteral("type"))
                  .toString() == QStringLiteral("object"),
          "tool schema should be parsed into the parameters object");

  const auto tool_choice = body.value(QStringLiteral("tool_choice")).toObject();
  Require(tool_choice.value(QStringLiteral("type")).toString() == QStringLiteral("function"),
          "tool_choice type should be function");
  Require(tool_choice.value(QStringLiteral("function"))
                  .toObject()
                  .value(QStringLiteral("name"))
                  .toString() == QStringLiteral("applyDocumentOperations"),
          "tool_choice should name the requested tool");
}

auto TestInvalidToolSchemaFallsBack() -> void {
  auto options = MakeOptions();
  options.tool_name = QStringLiteral("applyDocumentOperations");
  options.tool_schema_json = QStringLiteral("not-json");
  const auto body = cppwiki::ai::BuildLocalAiChatRequestBody(options);

  const auto tools = body.value(QStringLiteral("tools")).toArray();
  Require(tools.size() == 1, "tool definition should still be sent for an invalid schema");
  Require(tools.first()
              .toObject()
              .value(QStringLiteral("function"))
              .toObject()
              .value(QStringLiteral("parameters"))
              .toObject()
              .isEmpty(),
          "invalid schema should fall back to an empty parameters object");
}

}  // namespace

auto main() -> int {
  TestDefaultBody();
  TestModeSystemPrompts();
  TestDisableThinking();
  TestToolCallingBody();
  TestInvalidToolSchemaFallsBack();

  spdlog::info("cppwiki_ai_request_tests passed");
  return EXIT_SUCCESS;
}
