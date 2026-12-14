#ifndef CPPWIKI_SRC_CORE_AI_ENDPOINT_H_
#define CPPWIKI_SRC_CORE_AI_ENDPOINT_H_

#include <QChar>
#include <QString>
#include <QUrl>

#include "core/constants.h"
#include "core/qt_string.h"

namespace cppwiki::ai {

// Resolves the configured OpenAI-compatible provider URL to the full
// `/chat/completions` endpoint used by the local-key AI path (ADR-012 addendum).
// Accepts either a provider base URL ("https://api.openai.com/v1",
// "http://127.0.0.1:11434/v1") or an already complete endpoint ending in
// "/chat/completions". A host-only base URL gets the conventional "/v1" prefix.
// An empty value resolves to the default OpenAI endpoint. Returns an empty
// QString when the value is not a valid http(s) URL, so callers can surface a
// configuration error instead of issuing a malformed request.
[[nodiscard]] inline auto ChatCompletionsUrl(const QString& base_url) -> QString {
  auto trimmed = base_url.trimmed();
  if (trimmed.isEmpty()) {
    trimmed = ToQString(constants::kAiDefaultBaseUrl);
  }
  const QUrl parsed(trimmed);
  const auto scheme = parsed.scheme().toLower();
  if (!parsed.isValid() || (scheme != QLatin1String("http") && scheme != QLatin1String("https")) ||
      parsed.host().isEmpty()) {
    return {};
  }
  while (trimmed.endsWith(QLatin1Char('/'))) {
    trimmed.chop(1);
  }
  auto path = parsed.path();
  while (path.size() > 1 && path.endsWith(QLatin1Char('/'))) {
    path.chop(1);
  }
  if (path.endsWith(QLatin1String("/chat/completions"))) {
    return trimmed;
  }
  if (path.isEmpty() || path == QLatin1String("/")) {
    return trimmed + QStringLiteral("/v1/chat/completions");
  }
  return trimmed + QStringLiteral("/chat/completions");
}

}  // namespace cppwiki::ai

#endif  // CPPWIKI_SRC_CORE_AI_ENDPOINT_H_
