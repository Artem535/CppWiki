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
  Require(messages.size() == 1, "exactly one user message should be built");
  const auto message = messages.first().toObject();
  Require(message.value(QStringLiteral("role")).toString() == QStringLiteral("user"),
          "message role should be user");
  Require(message.value(QStringLiteral("content")).toString() ==
              QStringLiteral("rewrite: context\n\nimprove this"),
          "message content should combine mode, context and prompt");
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
  TestDisableThinking();
  TestToolCallingBody();
  TestInvalidToolSchemaFallsBack();

  spdlog::info("cppwiki_ai_request_tests passed");
  return EXIT_SUCCESS;
}
