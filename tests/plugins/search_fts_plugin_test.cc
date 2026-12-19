#include <QApplication>
#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QString>
#include <QTableWidget>
#include <QTreeWidget>
#include <QWidget>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "document/block_note_snapshot.h"
#include "document/document.h"
#include "document/document_kind.h"
#include "gui/unified_search_dialog.h"
#include "plugins/executor.h"
#include "plugins/host.h"
#include "plugins/manifest.h"
#include "plugins/search_fts/wiki_fts_plugin.h"
#include "plugins/surface.h"
#include "plugins/surface_renderer.h"
#include "storage/document_access.h"
#include "storage/file_document_repository.h"

namespace {

namespace document = cppwiki::document;
namespace gui = cppwiki::gui;
namespace plugins = cppwiki::plugins;
namespace storage = cppwiki::storage;

void Require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

auto MakeBlockNoteJson(const std::string& page_id, const std::string& title,
                       const std::string& text) -> QByteArray {
  const QJsonObject block{
      {QStringLiteral("id"), QStringLiteral("b1")},
      {QStringLiteral("type"), QStringLiteral("paragraph")},
      {QStringLiteral("content"), QJsonArray{QJsonObject{
                                      {QStringLiteral("type"), QStringLiteral("text")},
                                      {QStringLiteral("text"), QString::fromStdString(text)},
                                      {QStringLiteral("styles"), QJsonObject{}},
                                  }}},
  };
  return document::MakeBlockNoteSnapshotJson(page_id, title, QJsonArray{block});
}

auto MakeTempDirectory(std::string_view name) -> std::filesystem::path {
  const auto path = std::filesystem::temp_directory_path() / std::string(name);
  std::filesystem::remove_all(path);
  return path;
}

auto SaveRawDocument(const std::shared_ptr<storage::FileDocumentRepository>& repository,
                     const std::string& id, const std::string& title, document::DocumentKind kind,
                     std::string raw_json, std::int64_t content_version = 1) -> void {
  document::PageMetadata metadata;
  metadata.id = id;
  metadata.kind = kind;
  metadata.title = title;
  metadata.workspace_id = "engineering";
  metadata.created_at = "2026-12-18T10:00:00.000Z";
  metadata.updated_at = "2026-12-18T10:00:0" + std::to_string(content_version) + ".000Z";
  metadata.created_by = "tester";
  metadata.updated_by = "tester";
  metadata.content_version = content_version;
  storage::DocumentRecord record{.metadata = metadata, .raw_snapshot_json = std::move(raw_json)};
  Require(!repository->SaveDocument(record).error.has_value(), "the test document should save");
}

auto SaveDocument(const std::shared_ptr<storage::FileDocumentRepository>& repository,
                  const std::string& id, const std::string& title, document::DocumentKind kind,
                  const std::string& text, std::int64_t content_version = 1) -> void {
  SaveRawDocument(repository, id, title, kind, MakeBlockNoteJson(id, title, text).toStdString(),
                  content_version);
}

auto MakePlatformServices(plugins::IDocumentAccess* documents) -> plugins::PlatformServices {
  plugins::PlatformServices services;
  services.documents = documents;
  return services;
}

struct SearchHost {
  plugins::InlineExecutor executor;
  storage::RepositoryDocumentAccess access;
  plugins::PluginHost host;

  explicit SearchHost(const std::shared_ptr<storage::FileDocumentRepository>& repository,
                      std::string_view manifest = plugins::kWikiFtsManifest)
      : access(repository), host(executor, MakePlatformServices(&access)) {
    const auto error = host.Register(manifest, plugins::PluginTier::kNative,
                                     []() -> std::unique_ptr<plugins::IPlugin> {
                                       return std::make_unique<plugins::WikiFtsPlugin>();
                                     });
    Require(error.empty(), "the FTS plugin should register: " + error);
    host.LoadAll();
    host.StartAll();
    Require(host.State("cppwiki.search.fts") == plugins::PluginState::kStarted,
            "the FTS plugin should start");
  }
};

auto FindProviderResult(const std::vector<plugins::SearchProviderResult>& results)
    -> const plugins::SearchProviderResult* {
  for (const auto& result : results) {
    if (result.provider_id == "cppwiki.search.fts") {
      return &result;
    }
  }
  return nullptr;
}

constexpr std::string_view kRestrictedToWikiManifest = R"json({
  "id": "cppwiki.search.fts",
  "name": "Wiki full-text search",
  "version": "0.1.0",
  "api_version": 1,
  "min_platform_version": "0.4.0",
  "kind": "search-provider",
  "permissions": { "documents": { "read": ["wikiPage"] } }
})json";

constexpr std::string_view kRestrictedToTaskManifest = R"json({
  "id": "cppwiki.search.fts",
  "name": "Wiki full-text search",
  "version": "0.1.0",
  "api_version": 1,
  "min_platform_version": "0.4.0",
  "kind": "search-provider",
  "permissions": { "documents": { "read": ["task"] } }
})json";

class NoSearchPlugin final : public plugins::IPlugin {};

void TestProductionManifestGrantsNoUnexpectedAccess() {
  const auto parsed = plugins::ParseManifest(plugins::kWikiFtsManifest);
  Require(parsed.manifest.has_value(), "the production manifest should parse: " + parsed.error);
  const auto& permissions = parsed.manifest->permissions;
  Require(permissions.documents_read, "the provider should declare documents.read");
  Require(permissions.CanReadKind("wikiPage") && permissions.CanReadKind("task"),
          "documents.read * should expose every kind to the host filter");
  Require(!permissions.documents_write, "the provider should not declare documents.write");
  Require(!permissions.attachments_read && !permissions.attachments_write,
          "the provider should not declare attachment access");
  Require(!permissions.filesystem_plugin_data, "the provider should not declare filesystem access");
  Require(!permissions.models_read, "the provider should not declare model access");
  Require(permissions.network_hosts.empty(), "the provider should not declare network access");
  Require(permissions.credential_ids.empty(), "the provider should not declare credentials");
  Require(permissions.events_subscribe.empty(), "the provider should not subscribe to events");
  Require(permissions.CanPublish("search.hits.v1"), "the provider should declare hits publishing");
}

void TestRepositoryDocumentAccessAndWriteValidation() {
  const auto directory = MakeTempDirectory("cppwiki-document-access-test");
  const auto repository = std::make_shared<storage::FileDocumentRepository>(
      storage::FileDocumentRepositoryOptions{.storage_directory = directory});
  SaveDocument(repository, "doc-access", "Access note", document::DocumentKind::kWikiPage,
               "alpha searchable text");
  storage::RepositoryDocumentAccess access(repository);

  const auto read = access.Read("wikiPage", "doc-access");
  Require(read.has_value() && read->find("alpha searchable text") != std::string::npos,
          "Read should return the raw snapshot for the matching kind");
  Require(!access.Read("task", "doc-access").has_value(),
          "Read should reject a mismatched document kind");
  Require(access.List("wikiPage") == std::vector<std::string>{"doc-access"},
          "List should return live ids of the requested kind");
  Require(access.List("task").empty(), "List should reject a mismatched kind");
  const auto entries = access.ListDocuments();
  Require(entries.size() == 1 && entries.front().id == "doc-access" &&
              entries.front().title == "Access note" &&
              entries.front().text.find("Access note") != std::string::npos &&
              entries.front().text.find("alpha searchable text") != std::string::npos,
          "ListDocuments should expose metadata and extracted search text");

  Require(!access.Write("wikiPage", "doc-access", "{not json"),
          "an invalid snapshot should be rejected by DocumentValidator");
  auto loaded = repository->LoadDocument("doc-access");
  Require(loaded.document.has_value() && loaded.document->metadata.content_version == 1,
          "a rejected write should not change the document");
  const auto replacement = MakeBlockNoteJson("doc-access", "Access note", "beta replacement text");
  Require(access.Write("wikiPage", "doc-access", replacement.toStdString()),
          "a valid BlockNote snapshot should be accepted");
  loaded = repository->LoadDocument("doc-access");
  Require(loaded.document.has_value() && loaded.document->metadata.content_version == 2 &&
              loaded.document->raw_snapshot_json.find("beta replacement text") != std::string::npos,
          "a valid write should update the snapshot and advance its version");
  std::filesystem::remove_all(directory);
}

void TestUniquePhraseAndDeclarativeSurface() {
  const auto directory = MakeTempDirectory("cppwiki-fts-unique-test");
  const auto repository = std::make_shared<storage::FileDocumentRepository>(
      storage::FileDocumentRepositoryOptions{.storage_directory = directory});
  SaveDocument(repository, "plan", "Planning notes", document::DocumentKind::kWikiPage,
               "The zebra-quantum protocol is the unique phrase.");
  SearchHost context(repository);

  std::vector<std::string> event_payloads;
  context.host.Bus().Subscribe(
      "search.hits.v1", [&](std::string_view payload) { event_payloads.emplace_back(payload); });

  const auto results = context.host.Search("zebra quantum");
  const auto* result = FindProviderResult(results);
  Require(result != nullptr, "the host should call the FTS provider");
  Require(result->provider_name == "Wiki full-text search",
          "the host result should carry the provider identity");
  Require(result->response.status == plugins::SearchStatus::kOk, "a matching query should succeed");
  Require(result->response.hits.size() == 1, "the unique phrase should produce one hit");
  const auto& hit = result->response.hits.front();
  Require(hit.document_id == "plan" && hit.kind == "wikiPage" && hit.title == "Planning notes",
          "the hit should carry document provenance");
  Require(hit.span_start < hit.span_end, "the hit should carry a non-empty span");
  const auto entries = context.access.ListDocuments();
  Require(entries.size() == 1 && hit.span_end <= entries.front().text.size(),
          "the span should be inside the indexed text");
  const auto span = entries.front().text.substr(hit.span_start, hit.span_end - hit.span_start);
  Require(span.find("zebra") != std::string::npos && span.find("quantum") != std::string::npos,
          "the span should cover the matched phrase");
  Require(hit.snippet.find("zebra-quantum") != std::string::npos,
          "the snippet should show the matched phrase");
  Require(!event_payloads.empty() &&
              event_payloads.back().find("\"status\":\"ok\"") != std::string::npos,
          "the provider should publish a search.hits.v1 event");

  const auto* surface = context.host.Ui().Surface("cppwiki.search.fts", "results");
  Require(surface != nullptr, "the provider should publish its declarative result surface");
  Require(plugins::ValidateSurface(*surface).empty(), "the result surface should validate");
  plugins::SurfaceRenderContext render_context;
  render_context.surface_id = "results";
  render_context.on_event = [](const plugins::SurfaceEvent&) {};
  plugins::QtSurfaceRenderer renderer;
  std::unique_ptr<QWidget> rendered(renderer.Render(*surface, render_context));
  Require(rendered != nullptr, "the declarative surface should render");
  auto* table = rendered->findChild<QTableWidget*>();
  Require(table != nullptr && table->rowCount() >= 1,
          "the rendered result surface should contain the hit table");

  gui::UnifiedSearchDialog dialog(
      [&host = context.host](std::string_view query) { return host.Search(query); });
  auto* query = dialog.findChild<QLineEdit*>(QStringLiteral("unifiedSearchQuery"));
  auto* result_tree = dialog.findChild<QTreeWidget*>(QStringLiteral("unifiedSearchResults"));
  Require(query != nullptr && result_tree != nullptr,
          "the shell search dialog should provide its entry widgets");
  query->setText(QStringLiteral("zebra quantum"));
  dialog.RunSearch();
  Require(result_tree->topLevelItemCount() >= 1 &&
              result_tree->topLevelItem(0)->text(0) == QStringLiteral("Planning notes") &&
              result_tree->topLevelItem(0)->text(2) == QStringLiteral("Wiki full-text search"),
          "the shell entry point should list the provider hit with its provenance");
  std::filesystem::remove_all(directory);
}

void TestIndexMaintenanceWithoutRestart() {
  const auto directory = MakeTempDirectory("cppwiki-fts-maintenance-test");
  const auto repository = std::make_shared<storage::FileDocumentRepository>(
      storage::FileDocumentRepositoryOptions{.storage_directory = directory});
  SaveDocument(repository, "doc", "Original title", document::DocumentKind::kWikiPage,
               "first unique phrase");
  SearchHost context(repository);

  auto first_results = context.host.Search("first unique phrase");
  auto* provider = FindProviderResult(first_results);
  Require(provider != nullptr && provider->response.hits.size() == 1,
          "the initial document should be indexed");

  SaveDocument(repository, "doc", "Original title", document::DocumentKind::kWikiPage,
               "second unique phrase", 2);
  first_results = context.host.Search("first unique phrase");
  provider = FindProviderResult(first_results);
  Require(provider != nullptr && provider->response.status == plugins::SearchStatus::kOk &&
              provider->response.hits.empty(),
          "an update should remove the old phrase from the index");
  auto second_results = context.host.Search("second unique phrase");
  provider = FindProviderResult(second_results);
  Require(provider != nullptr && provider->response.hits.size() == 1,
          "an update should index the new phrase without a restart");

  SaveDocument(repository, "doc", "Renamed title", document::DocumentKind::kWikiPage,
               "second unique phrase", 3);
  auto renamed_results = context.host.Search("renamed title");
  provider = FindProviderResult(renamed_results);
  Require(provider != nullptr && provider->response.hits.size() == 1 &&
              provider->response.hits.front().title == "Renamed title",
          "a rename should be reflected in the title and index without a restart");

  Require(!repository->DeleteDocument("doc").error.has_value(), "the document should delete");
  auto deleted_results = context.host.Search("second unique phrase");
  provider = FindProviderResult(deleted_results);
  Require(provider != nullptr && provider->response.status == plugins::SearchStatus::kNoData &&
              provider->response.hits.empty() && !provider->response.message.empty(),
          "deleting the last document should yield an explicit no-data result");
  Require(context.host.Search("anything").size() == 1,
          "an empty index should still report the registered provider's explicit status");
  std::filesystem::remove_all(directory);
}

void TestEmptyWorkspaceIsExplicitNoData() {
  const auto directory = MakeTempDirectory("cppwiki-fts-empty-test");
  const auto repository = std::make_shared<storage::FileDocumentRepository>(
      storage::FileDocumentRepositoryOptions{.storage_directory = directory});
  SearchHost context(repository);
  const auto empty_results = context.host.Search("anything");
  const auto* result = FindProviderResult(empty_results);
  Require(result != nullptr, "the provider should be called on an empty workspace");
  Require(result->response.status == plugins::SearchStatus::kNoData &&
              result->response.hits.empty() && !result->response.message.empty(),
          "an empty workspace must be an explicit no-data result, not an empty success");

  gui::UnifiedSearchDialog dialog(
      [&host = context.host](std::string_view query) { return host.Search(query); });
  auto* query = dialog.findChild<QLineEdit*>(QStringLiteral("unifiedSearchQuery"));
  auto* results = dialog.findChild<QTreeWidget*>(QStringLiteral("unifiedSearchResults"));
  Require(query != nullptr && results != nullptr, "the shell dialog widgets should exist");
  query->setText(QStringLiteral("anything"));
  dialog.RunSearch();
  Require(results->topLevelItemCount() == 1 &&
              results->topLevelItem(0)->text(5).contains(QStringLiteral("No searchable")),
          "the shell should show the provider's explicit no-data state");

  SaveDocument(repository, "late", "Late arrival", document::DocumentKind::kWikiPage,
               "late unique phrase");
  const auto late_results = context.host.Search("late unique phrase");
  const auto* late_result = FindProviderResult(late_results);
  Require(late_result != nullptr && late_result->response.status == plugins::SearchStatus::kOk &&
              late_result->response.hits.size() == 1 &&
              late_result->response.hits.front().document_id == "late",
          "a document created after the plugin started should enter the index without restart");
  std::filesystem::remove_all(directory);
}

void TestReducedReadScopeIsHonored() {
  const auto directory = MakeTempDirectory("cppwiki-fts-scope-test");
  const auto repository = std::make_shared<storage::FileDocumentRepository>(
      storage::FileDocumentRepositoryOptions{.storage_directory = directory});
  SaveDocument(repository, "wiki", "Wiki note", document::DocumentKind::kWikiPage,
               "shared access phrase");
  SaveDocument(repository, "task", "Task note", document::DocumentKind::kTask,
               "shared access phrase");

  SearchHost wiki_only(repository, kRestrictedToWikiManifest);
  const auto wiki_results = wiki_only.host.Search("shared access phrase");
  const auto* wiki_result = FindProviderResult(wiki_results);
  Require(wiki_result != nullptr && wiki_result->response.hits.size() == 1 &&
              wiki_result->response.hits.front().document_id == "wiki" &&
              wiki_result->response.hits.front().kind == "wikiPage",
          "a wikiPage-only provider must not see task documents");

  SearchHost task_only(repository, kRestrictedToTaskManifest);
  const auto task_results = task_only.host.Search("shared access phrase");
  const auto* task_result = FindProviderResult(task_results);
  Require(task_result != nullptr && task_result->response.hits.size() == 1 &&
              task_result->response.hits.front().document_id == "task" &&
              task_result->response.hits.front().kind == "task",
          "a task-only provider must not see wiki documents");
  std::filesystem::remove_all(directory);
}

void TestUnicodeSearchAndTitleIndexing() {
  const auto directory = MakeTempDirectory("cppwiki-fts-unicode-test");
  const auto repository = std::make_shared<storage::FileDocumentRepository>(
      storage::FileDocumentRepositoryOptions{.storage_directory = directory});
  SaveDocument(repository, "ru", "Заметка", document::DocumentKind::kWikiPage,
               "Протокол зебры обсуждали на встрече.");
  SearchHost context(repository);
  const auto body_results = context.host.Search("протокол зебры");
  const auto* body_result = FindProviderResult(body_results);
  Require(body_result != nullptr && body_result->response.hits.size() == 1 &&
              body_result->response.hits.front().document_id == "ru",
          "Unicode search should match case-folded Cyrillic token pairs");
  const auto title_results = context.host.Search("заметка");
  const auto* title_result = FindProviderResult(title_results);
  Require(title_result != nullptr && title_result->response.hits.size() == 1,
          "the title should be part of the indexed text");
  std::filesystem::remove_all(directory);
}

void TestJsonKindPlainTextExtraction() {
  const auto directory = MakeTempDirectory("cppwiki-fts-json-test");
  const auto repository = std::make_shared<storage::FileDocumentRepository>(
      storage::FileDocumentRepositoryOptions{.storage_directory = directory});
  SaveRawDocument(
      repository, "api", "API description", document::DocumentKind::kOpenApiSpec,
      R"({"openapi":"3.0.0","info":{"title":"API","description":"json only unique phrase"},"paths":{}})");
  SearchHost context(repository);
  const auto results = context.host.Search("json only unique phrase");
  const auto* result = FindProviderResult(results);
  Require(result != nullptr && result->response.status == plugins::SearchStatus::kOk &&
              result->response.hits.size() == 1 &&
              result->response.hits.front().document_id == "api" &&
              result->response.hits.front().kind == "openApiSpec",
          "JSON-shaped document kinds should be searchable through their plain-text extractor");
  std::filesystem::remove_all(directory);
}

void TestRankingPrefersHigherTermFrequency() {
  const auto directory = MakeTempDirectory("cppwiki-fts-ranking-test");
  const auto repository = std::make_shared<storage::FileDocumentRepository>(
      storage::FileDocumentRepositoryOptions{.storage_directory = directory});
  SaveDocument(repository, "low", "Low", document::DocumentKind::kWikiPage, "alpha beta");
  SaveDocument(repository, "high", "High", document::DocumentKind::kWikiPage,
               "alpha beta alpha beta");
  SearchHost context(repository);
  const auto results = context.host.Search("alpha beta");
  const auto* result = FindProviderResult(results);
  Require(result != nullptr && result->response.hits.size() == 2,
          "both documents matching every query term should be returned");
  Require(result->response.hits[0].document_id == "high" &&
              result->response.hits[0].score > result->response.hits[1].score,
          "the hit with more term occurrences should rank first");
  std::filesystem::remove_all(directory);
}

void TestIndexRebuildsFromACleanPluginAfterRestart() {
  const auto directory = MakeTempDirectory("cppwiki-fts-restart-test");
  const auto repository = std::make_shared<storage::FileDocumentRepository>(
      storage::FileDocumentRepositoryOptions{.storage_directory = directory});
  SaveDocument(repository, "restart", "Restart note", document::DocumentKind::kWikiPage,
               "rebuild unique phrase");
  {
    SearchHost first(repository);
    const auto results = first.host.Search("rebuild unique phrase");
    const auto* result = FindProviderResult(results);
    Require(result != nullptr && result->response.hits.size() == 1,
            "the first instance should index the existing workspace");
    first.host.StopAll();
    Require(first.host.State("cppwiki.search.fts") == plugins::PluginState::kStopped,
            "stopping the provider should clear its lifecycle state");
  }
  {
    SearchHost second(repository);
    const auto results = second.host.Search("rebuild unique phrase");
    const auto* result = FindProviderResult(results);
    Require(result != nullptr && result->response.status == plugins::SearchStatus::kOk &&
                result->response.hits.size() == 1,
            "a fresh plugin instance should rebuild the index from the workspace");
  }
  std::filesystem::remove_all(directory);
}

void TestHostRejectsSearchKindWithoutInterfaceAndHandlesDisabledPlugin() {
  const auto directory = MakeTempDirectory("cppwiki-fts-kind-test");
  const auto repository = std::make_shared<storage::FileDocumentRepository>(
      storage::FileDocumentRepositoryOptions{.storage_directory = directory});
  storage::RepositoryDocumentAccess access(repository);
  plugins::InlineExecutor executor;
  plugins::PlatformServices services;
  services.documents = &access;
  plugins::PluginHost host(executor, services);
  constexpr std::string_view manifest = R"json({
    "id": "cppwiki.search.fake",
    "name": "Broken search",
    "version": "0.1.0",
    "api_version": 1,
    "min_platform_version": "0.4.0",
    "kind": "search-provider",
    "permissions": {}
  })json";
  Require(host.Register(manifest, plugins::PluginTier::kNative,
                        []() -> std::unique_ptr<plugins::IPlugin> {
                          return std::make_unique<NoSearchPlugin>();
                        })
              .empty(),
          "the mis-typed plugin should register");
  host.LoadAll();
  host.StartAll();
  Require(host.State("cppwiki.search.fake") == plugins::PluginState::kFailed,
          "a search-provider plugin without ISearchProvider should fail to load");
  Require(host.Search("anything").empty(),
          "no started provider means an empty shell result set without an error");

  plugins::InlineExecutor disabled_executor;
  plugins::PluginHost disabled_host(disabled_executor, services);
  disabled_host.LoadAll();
  disabled_host.StartAll();
  Require(disabled_host.Search("anything").empty(),
          "a disabled provider list should leave the shell working with no results");

  gui::UnifiedSearchDialog disabled_dialog(
      [&disabled_host](std::string_view query) { return disabled_host.Search(query); });
  auto* disabled_query =
      disabled_dialog.findChild<QLineEdit*>(QStringLiteral("unifiedSearchQuery"));
  auto* disabled_status = disabled_dialog.findChild<QLabel*>(QStringLiteral("unifiedSearchStatus"));
  Require(disabled_query != nullptr && disabled_status != nullptr,
          "the shell dialog should provide its entry widgets");
  disabled_query->setText(QStringLiteral("anything"));
  disabled_dialog.RunSearch();
  Require(disabled_status->text() == QStringLiteral("No search providers are available."),
          "the shell should remain usable when the plugin is disabled");
  std::filesystem::remove_all(directory);
}

}  // namespace

int main(int argc, char** argv) {
  qputenv("QT_QPA_PLATFORM", QByteArray("offscreen"));
  QApplication application(argc, argv);
  TestProductionManifestGrantsNoUnexpectedAccess();
  TestRepositoryDocumentAccessAndWriteValidation();
  TestUniquePhraseAndDeclarativeSurface();
  TestIndexMaintenanceWithoutRestart();
  TestEmptyWorkspaceIsExplicitNoData();
  TestReducedReadScopeIsHonored();
  TestUnicodeSearchAndTitleIndexing();
  TestJsonKindPlainTextExtraction();
  TestRankingPrefersHigherTermFrequency();
  TestIndexRebuildsFromACleanPluginAfterRestart();
  TestHostRejectsSearchKindWithoutInterfaceAndHandlesDisabledPlugin();
  std::cout << "search FTS plugin tests passed\n";
  return EXIT_SUCCESS;
}
