#include "core/ai_endpoint.h"

#include <spdlog/spdlog.h>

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

auto TestEmptyFallsBackToDefault() -> void {
  Require(cppwiki::ai::ChatCompletionsUrl(QString()) ==
              QStringLiteral("https://api.openai.com/v1/chat/completions"),
          "empty url should resolve to the default OpenAI endpoint");
  Require(cppwiki::ai::ChatCompletionsUrl(QStringLiteral("   ")) ==
              QStringLiteral("https://api.openai.com/v1/chat/completions"),
          "whitespace-only url should resolve to the default OpenAI endpoint");
}

auto TestBaseUrlResolution() -> void {
  Require(cppwiki::ai::ChatCompletionsUrl(QStringLiteral("https://api.openai.com/v1")) ==
              QStringLiteral("https://api.openai.com/v1/chat/completions"),
          "base url ending in /v1 should get /chat/completions appended");
  Require(cppwiki::ai::ChatCompletionsUrl(QStringLiteral("http://127.0.0.1:11434/v1/")) ==
              QStringLiteral("http://127.0.0.1:11434/v1/chat/completions"),
          "trailing slash should be ignored");
  Require(cppwiki::ai::ChatCompletionsUrl(QStringLiteral("http://localhost:11434")) ==
              QStringLiteral("http://localhost:11434/v1/chat/completions"),
          "host-only base url should get the conventional /v1 prefix");
  Require(cppwiki::ai::ChatCompletionsUrl(QStringLiteral("  https://ai.example/api/v1  ")) ==
              QStringLiteral("https://ai.example/api/v1/chat/completions"),
          "surrounding whitespace should be trimmed and custom base paths preserved");
}

auto TestFullEndpointIsKept() -> void {
  Require(cppwiki::ai::ChatCompletionsUrl(
              QStringLiteral("https://api.openai.com/v1/chat/completions")) ==
              QStringLiteral("https://api.openai.com/v1/chat/completions"),
          "a complete chat completions endpoint should be used as-is");
  Require(cppwiki::ai::ChatCompletionsUrl(
              QStringLiteral("https://openrouter.ai/api/v1/chat/completions/")) ==
              QStringLiteral("https://openrouter.ai/api/v1/chat/completions"),
          "a complete endpoint with a trailing slash should be normalized");
}

auto TestInvalidUrlsAreRejected() -> void {
  Require(cppwiki::ai::ChatCompletionsUrl(QStringLiteral("localhost:11434")).isEmpty(),
          "a url without an http(s) scheme should be rejected");
  Require(cppwiki::ai::ChatCompletionsUrl(QStringLiteral("ftp://ai.example/v1")).isEmpty(),
          "a non-http(s) scheme should be rejected");
  Require(cppwiki::ai::ChatCompletionsUrl(QStringLiteral("https://")).isEmpty(),
          "a url without a host should be rejected");
}

}  // namespace

auto main() -> int {
  TestEmptyFallsBackToDefault();
  TestBaseUrlResolution();
  TestFullEndpointIsKept();
  TestInvalidUrlsAreRejected();

  spdlog::info("cppwiki_ai_endpoint_tests passed");
  return EXIT_SUCCESS;
}
