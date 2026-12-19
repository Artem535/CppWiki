#include "plugins/search_fts/wiki_fts_plugin.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QString>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "plugins/api/services.h"
#include "plugins/host.h"

namespace cppwiki::plugins {
namespace {

constexpr std::size_t kMaxHits = 50;
constexpr qsizetype kSnippetContextBefore = 40;
constexpr qsizetype kSnippetContextAfter = 80;

struct Token {
  QString folded;
  qsizetype utf16_start = 0;
  qsizetype utf16_end = 0;
  std::size_t start_byte = 0;
  std::size_t end_byte = 0;
};

struct IndexedDocument {
  std::string id;
  std::string kind;
  std::string title;
  std::string workspace_id;
  std::string updated_at;
  std::int64_t content_version = 0;
  std::string source_text;
  QString text;
  std::vector<Token> tokens;
};

auto FoldedToken(const QString& token) -> QString {
  return token.normalized(QString::NormalizationForm_C).toCaseFolded();
}

auto Tokenize(const QString& text) -> std::vector<Token> {
  static const QRegularExpression pattern(QStringLiteral("[\\p{L}\\p{N}_]+"));
  std::vector<Token> tokens;
  for (auto iterator = pattern.globalMatch(text); iterator.hasNext();) {
    const auto match = iterator.next();
    Token token;
    token.folded = FoldedToken(match.captured(0));
    token.utf16_start = match.capturedStart();
    token.utf16_end = match.capturedEnd();
    token.start_byte = static_cast<std::size_t>(text.left(token.utf16_start).toUtf8().size());
    token.end_byte = static_cast<std::size_t>(text.left(token.utf16_end).toUtf8().size());
    if (!token.folded.isEmpty()) {
      tokens.push_back(std::move(token));
    }
  }
  return tokens;
}

auto SplitQuery(std::string_view query) -> QStringList {
  const auto text = QString::fromUtf8(query.data(), static_cast<qsizetype>(query.size()));
  static const QRegularExpression pattern(QStringLiteral("[\\p{L}\\p{N}_]+"));
  QStringList terms;
  for (auto iterator = pattern.globalMatch(text); iterator.hasNext();) {
    const auto folded = FoldedToken(iterator.next().captured(0));
    if (!folded.isEmpty() && !terms.contains(folded)) {
      terms.append(folded);
    }
  }
  return terms;
}

auto BuildIndexedDocument(const DocumentAccessEntry& entry) -> IndexedDocument {
  IndexedDocument document;
  document.id = entry.id;
  document.kind = entry.kind;
  document.title = entry.title;
  document.workspace_id = entry.workspace_id;
  document.updated_at = entry.updated_at;
  document.content_version = entry.content_version;
  document.source_text = entry.text;
  document.text = QString::fromUtf8(entry.text.data(), static_cast<qsizetype>(entry.text.size()));
  document.tokens = Tokenize(document.text);
  return document;
}

auto SameIndexedInputs(const IndexedDocument& document, const DocumentAccessEntry& entry) -> bool {
  return document.content_version == entry.content_version && document.updated_at == entry.updated_at &&
         document.source_text == entry.text && document.title == entry.title &&
         document.kind == entry.kind && document.workspace_id == entry.workspace_id;
}

auto SanitizeSurfaceText(QString text) -> std::string {
  text.replace(QStringLiteral("://"), QStringLiteral("[:]//"));
  if (text.size() > 4000) {
    text = text.left(4000) + QStringLiteral("...");
  }
  return text.toStdString();
}

auto MakeSnippet(const IndexedDocument& document, std::size_t first_token,
                 std::size_t last_token) -> std::string {
  if (first_token >= document.tokens.size() || last_token >= document.tokens.size() ||
      first_token > last_token) {
    return {};
  }
  const auto begin = std::max<qsizetype>(
      0, document.tokens[first_token].utf16_start - kSnippetContextBefore);
  const auto end = std::min<qsizetype>(
      document.text.size(), document.tokens[last_token].utf16_end + kSnippetContextAfter);
  QString snippet = document.text.mid(begin, end - begin).simplified();
  if (begin > 0) {
    snippet.prepend(QStringLiteral("... "));
  }
  if (end < document.text.size()) {
    snippet.append(QStringLiteral(" ..."));
  }
  return SanitizeSurfaceText(snippet);
}

auto MakeStatusSurface(const QString& title, const QString& message) -> SurfaceNode {
  SurfaceNode root;
  root.type = "panel";
  root.title = "Wiki search";
  SurfaceNode heading;
  heading.type = "text";
  heading.text = SanitizeSurfaceText(title);
  root.children.push_back(std::move(heading));
  SurfaceNode detail;
  detail.type = "text";
  detail.text = SanitizeSurfaceText(message);
  root.children.push_back(std::move(detail));
  return root;
}

auto MakeResultsSurface(const QString& query, const SearchResponse& response) -> SurfaceNode {
  if (response.status == SearchStatus::kNoData) {
    return MakeStatusSurface(QStringLiteral("Wiki search"),
                             response.message.empty() ? QStringLiteral("No searchable data is available.")
                                                      : QString::fromStdString(response.message));
  }
  if (response.status == SearchStatus::kError) {
    return MakeStatusSurface(QStringLiteral("Wiki search"),
                             response.message.empty() ? QStringLiteral("The search provider failed.")
                                                      : QString::fromStdString(response.message));
  }
  if (response.hits.empty()) {
    return MakeStatusSurface(QStringLiteral("Wiki search: %1").arg(query),
                             QStringLiteral("No matches."));
  }

  SurfaceNode root;
  root.type = "panel";
  root.title = "Wiki search";
  SurfaceNode heading;
  heading.type = "text";
  heading.text = SanitizeSurfaceText(
      QStringLiteral("Wiki search: %1 (%2 result(s))").arg(query).arg(response.hits.size()));
  root.children.push_back(std::move(heading));

  SurfaceNode table;
  table.type = "table";
  table.columns = {"Title", "Kind", "Snippet", "Score", "Span"};
  for (const auto& hit : response.hits) {
    table.rows.push_back({
        SanitizeSurfaceText(QString::fromStdString(hit.title)),
        hit.kind,
        SanitizeSurfaceText(QString::fromStdString(hit.snippet)),
        QString::number(hit.score, 'f', 2).toStdString(),
        (std::to_string(hit.span_start) + ".." + std::to_string(hit.span_end)),
    });
  }
  root.children.push_back(std::move(table));
  return root;
}

auto MakeEventPayload(std::string_view query, const SearchResponse& response) -> QJsonObject {
  QJsonArray hits;
  for (const auto& hit : response.hits) {
    hits.append(QJsonObject{
        {QStringLiteral("document_id"), QString::fromStdString(hit.document_id)},
        {QStringLiteral("kind"), QString::fromStdString(hit.kind)},
        {QStringLiteral("title"), QString::fromStdString(hit.title)},
        {QStringLiteral("workspace_id"), QString::fromStdString(hit.workspace_id)},
        {QStringLiteral("snippet"), QString::fromStdString(hit.snippet)},
        {QStringLiteral("span_start"), static_cast<qint64>(hit.span_start)},
        {QStringLiteral("span_end"), static_cast<qint64>(hit.span_end)},
        {QStringLiteral("score"), hit.score},
    });
  }
  return QJsonObject{
      {QStringLiteral("query"), QString::fromUtf8(query.data(), static_cast<qsizetype>(query.size()))},
      {QStringLiteral("provider_id"), QStringLiteral("cppwiki.search.fts")},
      {QStringLiteral("status"), QString::fromUtf8(ToString(response.status).data(),
                                                   static_cast<qsizetype>(ToString(response.status).size()))},
      {QStringLiteral("message"), QString::fromStdString(response.message)},
      {QStringLiteral("hits"), hits},
  };
}

}  // namespace

struct WikiFtsPlugin::State {
  mutable std::mutex mutex;
  IPluginContext* context = nullptr;
  std::map<std::string, IndexedDocument> index;
};

WikiFtsPlugin::WikiFtsPlugin() : state_(std::make_shared<State>()) {}

WikiFtsPlugin::~WikiFtsPlugin() {
  Stop();
}

auto WikiFtsPlugin::Start(IPluginContext& context) -> bool {
  std::lock_guard lock(state_->mutex);
  if (state_->context != nullptr) {
    return true;
  }
  state_->context = &context;
  // Build the initial index through the scoped DocumentAccess facade. Every query reconciles
  // again, so a document created after start (or after a clean empty index) is picked up without
  // a restart.
  auto entries = context.Documents().ListDocuments();
  std::map<std::string, IndexedDocument> next;
  for (auto& entry : entries) {
    next.emplace(entry.id, BuildIndexedDocument(entry));
  }
  state_->index = std::move(next);
  return true;
}

void WikiFtsPlugin::Stop() {
  std::lock_guard lock(state_->mutex);
  state_->context = nullptr;
  state_->index.clear();
}

auto WikiFtsPlugin::Search(std::string_view query) -> SearchResponse {
  std::unique_lock lock(state_->mutex);
  if (state_->context == nullptr) {
    return SearchResponse{.status = SearchStatus::kError,
                          .hits = {},
                          .message = "Search provider is not started."};
  }
  auto* context = state_->context;

  auto entries = state_->context->Documents().ListDocuments();
  std::map<std::string, IndexedDocument> next;
  for (auto& entry : entries) {
    const auto existing = state_->index.find(entry.id);
    if (existing != state_->index.end() && SameIndexedInputs(existing->second, entry)) {
      next.emplace(entry.id, std::move(existing->second));
    } else {
      next.emplace(entry.id, BuildIndexedDocument(entry));
    }
  }
  state_->index = std::move(next);

  SearchResponse response;
  if (state_->index.empty()) {
    response.status = SearchStatus::kNoData;
    response.message = "No searchable documents are available.";
    lock.unlock();
    Publish(context, query, response);
    return response;
  }

  const auto terms = SplitQuery(query);
  if (terms.isEmpty()) {
    response.status = SearchStatus::kOk;
    lock.unlock();
    Publish(context, query, response);
    return response;
  }

  for (const auto& [id, document] : state_->index) {
    std::vector<std::size_t> term_counts(static_cast<std::size_t>(terms.size()), 0);
    for (const auto& token : document.tokens) {
      for (std::size_t index = 0; index < static_cast<std::size_t>(terms.size()); ++index) {
        if (token.folded == terms[static_cast<qsizetype>(index)]) {
          ++term_counts[index];
        }
      }
    }
    bool all_present = true;
    for (const auto count : term_counts) {
      if (count == 0) {
        all_present = false;
        break;
      }
    }
    if (!all_present) {
      continue;
    }

    // Find the shortest token window containing every query term; this gives a meaningful
    // provenance span and snippet instead of a document-wide range when terms are far apart.
    QStringList term_list = terms;
    std::vector<int> counts(static_cast<std::size_t>(term_list.size()), 0);
    std::size_t required = static_cast<std::size_t>(term_list.size());
    std::size_t left = 0;
    std::size_t best_left = 0;
    std::size_t best_right = 0;
    std::size_t best_length = document.tokens.size() + 1;
    std::size_t covered = 0;
    for (std::size_t right = 0; right < document.tokens.size(); ++right) {
      const auto term_index = term_list.indexOf(document.tokens[right].folded);
      if (term_index >= 0) {
        const auto index = static_cast<std::size_t>(term_index);
        if (counts[index] == 0) {
          ++covered;
        }
        ++counts[index];
      }
      while (covered == required) {
        const auto length = right - left + 1;
        if (length < best_length) {
          best_length = length;
          best_left = left;
          best_right = right;
        }
        const auto left_index = term_list.indexOf(document.tokens[left].folded);
        if (left_index >= 0) {
          const auto index = static_cast<std::size_t>(left_index);
          --counts[index];
          if (counts[index] == 0) {
            --covered;
          }
        }
        ++left;
      }
    }

    double score = 0.0;
    for (const auto count : term_counts) {
      score += static_cast<double>(count);
    }
    if (best_length != document.tokens.size() + 1) {
      // A compact phrase-like window ranks above scattered term matches.
      score += 2.0 / static_cast<double>(best_length);
    }

    SearchHit hit;
    hit.document_id = id;
    hit.kind = document.kind;
    hit.title = document.title;
    hit.workspace_id = document.workspace_id;
    hit.score = score;
    hit.span_start = document.tokens[best_left].start_byte;
    hit.span_end = document.tokens[best_right].end_byte;
    hit.snippet = MakeSnippet(document, best_left, best_right);
    response.hits.push_back(std::move(hit));
  }

  std::sort(response.hits.begin(), response.hits.end(), [](const SearchHit& left, const SearchHit& right) {
    if (left.score != right.score) {
      return left.score > right.score;
    }
    if (left.title != right.title) {
      return left.title < right.title;
    }
    return left.document_id < right.document_id;
  });
  if (response.hits.size() > kMaxHits) {
    response.hits.resize(kMaxHits);
  }
  response.status = SearchStatus::kOk;
  lock.unlock();
  Publish(context, query, response);
  return response;
}

void WikiFtsPlugin::Publish(IPluginContext* context, std::string_view query,
                            const SearchResponse& response) {
  if (context == nullptr) {
    return;
  }
  context->Events().Publish(
      "search.hits.v1",
      QJsonDocument(MakeEventPayload(query, response)).toJson(QJsonDocument::Compact).toStdString());
  context->Ui().UpdateSurface(
      "results", MakeResultsSurface(
                     QString::fromUtf8(query.data(), static_cast<qsizetype>(query.size())), response));
}

auto RegisterWikiFtsPlugin(PluginHost& host) -> std::string {
  return host.Register(kWikiFtsManifest, PluginTier::kNative,
                       []() -> std::unique_ptr<IPlugin> { return std::make_unique<WikiFtsPlugin>(); });
}

}  // namespace cppwiki::plugins
