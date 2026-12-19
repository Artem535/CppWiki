#include "plugins/outline_connector/outline_connector_plugin.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QUrl>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "document/document.h"
#include "document/markdown_page_schema.h"
#include "plugins/executor.h"
#include "plugins/host.h"
#include "plugins/manifest.h"
#include "plugins/search_fts/wiki_fts_plugin.h"
#include "plugins/surface.h"
#include "storage/document_access.h"
#include "storage/file_document_repository.h"

namespace {

namespace document = cppwiki::document;
namespace plugins = cppwiki::plugins;
namespace storage = cppwiki::storage;

void Require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

auto WaitUntil(const std::function<bool()>& predicate,
               std::chrono::milliseconds timeout = std::chrono::seconds(8)) -> bool {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (std::chrono::steady_clock::now() < deadline) {
    if (predicate()) {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return predicate();
}

class FakeSettings final : public plugins::IPluginSettings {
 public:
  auto Get(std::string_view key) -> std::optional<std::string> override {
    const auto found = values.find(std::string(key));
    return found == values.end() ? std::nullopt : std::optional<std::string>(found->second);
  }
  auto Set(std::string_view key, std::string_view value) -> bool override {
    values[std::string(key)] = std::string(value);
    return true;
  }
  std::map<std::string, std::string> values;
};

class FakeCredentials final : public plugins::ICredentials {
 public:
  explicit FakeCredentials(std::optional<std::string> value) : token(std::move(value)) {}
  auto Acquire(std::string_view credential_id) -> std::optional<std::string> override {
    if (credential_id != "outline-token") {
      return std::nullopt;
    }
    ++acquires;
    return token;
  }
  std::optional<std::string> token;
  std::atomic<int> acquires{0};
};

struct StubCollection {
  std::string id;
  std::string name;
};

struct StubDocument {
  std::string id;
  std::string title;
  std::string text;
  std::string url;
  std::string collection_id;
  std::string revision;
  std::string updated_at;
  std::string archived_at;
};

class OutlineStub final : public plugins::INetworkBroker {
 public:
  auto Request(const plugins::NetworkRequest& request) -> plugins::NetworkResponse override {
    std::lock_guard lock(mutex);
    ++requests;
    const auto url = QUrl(QString::fromStdString(request.url));
    if (!request.url.starts_with("https://saleswiki.raftds.com/api/")) {
      return plugins::NetworkResponse{0, {}, "unexpected Outline URL"};
    }
    if (fail_next > 0) {
      --fail_next;
      return plugins::NetworkResponse{0, {}, "simulated network failure"};
    }
    if (forced_status != 0) {
      return plugins::NetworkResponse{forced_status, "{}", {}};
    }
    const auto body =
        QJsonDocument::fromJson(
            QByteArray(request.body.data(), static_cast<qsizetype>(request.body.size())))
            .object();
    const auto offset = body.value(QStringLiteral("offset")).toInt();
    const auto limit = body.value(QStringLiteral("limit")).toInt(100);
    if (request.url.find("collections.list") != std::string::npos) {
      ++collection_requests;
      QJsonArray data;
      for (std::size_t index = static_cast<std::size_t>(offset);
           index < collections.size() && data.size() < limit; ++index) {
        data.append(QJsonObject{
            {QStringLiteral("id"), QString::fromStdString(collections[index].id)},
            {QStringLiteral("name"), QString::fromStdString(collections[index].name)},
        });
      }
      return Ok(QJsonObject{
          {QStringLiteral("data"), data},
          {QStringLiteral("pagination"),
           QJsonObject{{QStringLiteral("total"), static_cast<int>(collections.size())}}},
      });
    }
    if (request.url.find("documents.list") != std::string::npos) {
      ++document_requests;
      std::vector<StubDocument> ordered = documents;
      std::sort(ordered.begin(), ordered.end(),
                [](const StubDocument& left, const StubDocument& right) {
                  return left.updated_at > right.updated_at;
                });
      QJsonArray data;
      for (std::size_t index = static_cast<std::size_t>(offset);
           index < ordered.size() && data.size() < limit; ++index) {
        const auto& doc = ordered[index];
        data.append(QJsonObject{
            {QStringLiteral("id"), QString::fromStdString(doc.id)},
            {QStringLiteral("title"), QString::fromStdString(doc.title)},
            {QStringLiteral("text"), QString::fromStdString(doc.text)},
            {QStringLiteral("url"), QString::fromStdString(doc.url)},
            {QStringLiteral("collectionId"), QString::fromStdString(doc.collection_id)},
            {QStringLiteral("revision"), QString::fromStdString(doc.revision)},
            {QStringLiteral("updatedAt"), QString::fromStdString(doc.updated_at)},
            {QStringLiteral("archivedAt"),
             doc.archived_at.empty() ? QJsonValue()
                                     : QJsonValue(QString::fromStdString(doc.archived_at))},
        });
      }
      return Ok(QJsonObject{
          {QStringLiteral("data"), data},
          {QStringLiteral("pagination"),
           QJsonObject{{QStringLiteral("total"), static_cast<int>(ordered.size())}}},
      });
    }
    (void)url;
    return plugins::NetworkResponse{404, "{}", {}};
  }

  std::mutex mutex;
  std::vector<StubCollection> collections;
  std::vector<StubDocument> documents;
  int fail_next = 0;
  int forced_status = 0;
  int requests = 0;
  int collection_requests = 0;
  int document_requests = 0;

 private:
  static auto Ok(const QJsonObject& object) -> plugins::NetworkResponse {
    const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
    return plugins::NetworkResponse{
        200, std::string(bytes.constData(), static_cast<std::size_t>(bytes.size())), {}};
  }
};

struct TestContext {
  plugins::InlineExecutor executor;
  FakeSettings settings;
  FakeCredentials credentials;
  storage::RepositoryDocumentAccess access;
  std::filesystem::path data_root;
  std::unique_ptr<plugins::PluginHost> host;
  plugins::OutlineConnectorPlugin* plugin = nullptr;

  TestContext(const std::shared_ptr<storage::FileDocumentRepository>& repository,
              std::shared_ptr<OutlineStub> stub, std::optional<std::string> token,
              std::string data_name)
      : credentials(std::move(token)), access(repository), stub_(std::move(stub)) {
    data_root = std::filesystem::temp_directory_path() / ("cppwiki-outline-" + data_name);
    std::filesystem::remove_all(data_root);
    settings.values[std::string(plugins::kOutlineBaseUrlSettingsKey)] =
        std::string(plugins::kOutlineBaseUrlDefault);
    settings.values[std::string(plugins::kOutlineWorkspaceSettingsKey)] =
        std::string(plugins::kOutlineWorkspaceDefault);
    settings.values[std::string(plugins::kOutlineSyncIntervalSettingsKey)] = "3600";
    plugins::PlatformServices services;
    services.documents = &access;
    services.settings = &settings;
    services.network = stub_.get();
    services.credentials = &credentials;
    services.plugin_data_root = data_root;
    host = std::make_unique<plugins::PluginHost>(executor, std::move(services));
    Require(host->Register(plugins::kOutlineConnectorManifest, plugins::PluginTier::kNative,
                           [this]() -> std::unique_ptr<plugins::IPlugin> {
                             auto instance = std::make_unique<plugins::OutlineConnectorPlugin>();
                             plugin = instance.get();
                             return instance;
                           })
                .empty(),
            "the Outline connector should register");
    Require(plugins::RegisterWikiFtsPlugin(*host).empty(),
            "the search provider should register alongside the connector");
    host->LoadAll();
    host->StartAll();
    Require(host->State(plugins::kOutlineConnectorPluginId) == plugins::PluginState::kStarted,
            "the Outline connector should start");
  }

  ~TestContext() {
    if (host) {
      host->StopAll();
    }
    std::filesystem::remove_all(data_root);
  }

  auto WaitForInitialSync() -> bool {
    return WaitUntil([this] {
      const auto status = plugin->Status();
      return !status.last_synced_at.empty() || status.state == plugins::ConnectorState::kError;
    });
  }

  auto WaitForDocumentRequestsGreaterThan(int previous) -> bool {
    return WaitUntil([this, previous] {
      std::lock_guard lock(stub_->mutex);
      return stub_->document_requests > previous;
    });
  }

  auto Status() const -> plugins::ConnectorStatus {
    return plugin->Status();
  }

 private:
  std::shared_ptr<OutlineStub> stub_;
};

auto MakeRepository(std::string_view name) -> std::shared_ptr<storage::FileDocumentRepository> {
  const auto directory = std::filesystem::temp_directory_path() / std::string(name);
  std::filesystem::remove_all(directory);
  return std::make_shared<storage::FileDocumentRepository>(
      storage::FileDocumentRepositoryOptions{.storage_directory = directory});
}

auto MakeStubWithTwoDocuments() -> std::shared_ptr<OutlineStub> {
  auto stub = std::make_shared<OutlineStub>();
  stub->collections = {{"collection-1", "Sales"}, {"collection-2", "Playbooks"}};
  stub->documents = {
      {.id = "doc-1",
       .title = "Enterprise playbook",
       .text = "# Enterprise\n\nUnique sales phrase in the outline page.",
       .url = "/doc/enterprise",
       .collection_id = "collection-2",
       .revision = "1",
       .updated_at = "2026-12-18T10:00:01.000Z"},
      {.id = "doc-2",
       .title = "Pricing notes",
       .text = "Pricing discussion for the sales team.",
       .url = "/doc/pricing",
       .collection_id = "collection-1",
       .revision = "1",
       .updated_at = "2026-12-18T10:00:00.000Z"},
  };
  return stub;
}

void TestManifestAndHostInterface() {
  const auto parsed = plugins::ParseManifest(plugins::kOutlineConnectorManifest);
  Require(parsed.manifest.has_value(), "the Outline connector manifest should parse");
  const auto& permissions = parsed.manifest->permissions;
  Require(permissions.CanReadKind("markdownPage") && permissions.CanWriteKind("markdownPage"),
          "the connector should declare markdownPage read/write access");
  Require(permissions.CanReachHost("saleswiki.raftds.com"),
          "the connector should allowlist the saleswiki host");
  Require(permissions.CanUseCredential("outline-token"),
          "the connector should declare its credential handle");
  Require(permissions.filesystem_plugin_data, "the connector needs plugin-data for its cursor");
  Require(permissions.CanPublish("connector.outline.status.v1") &&
              permissions.CanSubscribe("connector.outline.command.v1"),
          "the connector should declare its status/command topics");
  Require(
      !permissions.document_write_kinds.empty() && !permissions.CanUseCredential("unrelated-token"),
      "the connector should not receive unrelated credentials");
}

void TestFirstSyncCreatesReadOnlyPagesAndSearchFindsThem() {
  const auto repository = MakeRepository("cppwiki-outline-first-test");
  const auto stub = MakeStubWithTwoDocuments();
  TestContext context(repository, stub, "outline-secret-token", "first");
  Require(context.WaitForInitialSync(), "the first Outline sync should finish");
  const auto status = context.Status();
  Require(status.state == plugins::ConnectorState::kIdle && status.imported == 2,
          "the first sync should import both pages");
  Require(status.removed == 0 && status.conflicts == 0,
          "a clean first sync should have no deletions or conflicts");

  const auto entries = context.access.ListDocuments();
  Require(entries.size() == 2, "both imported pages should be visible through DocumentAccess");
  for (const auto& entry : entries) {
    Require(entry.kind == "markdownPage" && entry.workspace_id == "sales-wiki",
            "imports should be read-only markdown pages in the sales-wiki workspace");
    Require(entry.text.find("sales") != std::string::npos,
            "the search text should include the imported page body");
  }
  const auto enterprise = context.access.Read("markdownPage", "outline-doc-1");
  Require(enterprise.has_value(), "the imported page body should be readable");
  document::MarkdownPageDocument parsed;
  Require(document::ParseMarkdownPageDocument(*enterprise, &parsed, nullptr),
          "the imported page snapshot should parse");
  Require(parsed.source.system == "outline" && parsed.source.collection_name == "Playbooks" &&
              parsed.source.document_id == "doc-1" && parsed.source.revision == "1" &&
              parsed.source.url == "https://saleswiki.raftds.com/doc/enterprise",
          "the imported page should carry source provenance");

  const auto definitions = repository->ListPropertyDefinitions("sales-wiki");
  Require(!definitions.error.has_value() && definitions.definitions.size() >= 6,
          "the connector should materialize the kind's provenance property definitions");
  std::map<std::string, std::string> definition_names;
  for (const auto& definition : definitions.definitions) {
    definition_names.emplace(definition.id, definition.name);
  }
  const auto values = repository->ListPagePropertyValues("sales-wiki", "outline-doc-1");
  Require(!values.error.has_value() && !values.values.empty(),
          "the imported page should have typed provenance property values");
  std::map<std::string, std::string> imported_properties;
  for (const auto& value : values.values) {
    const auto name = definition_names.find(value.property_definition_id);
    if (name != definition_names.end() && !value.values.empty()) {
      imported_properties[name->second] = value.values.front();
    }
  }
  Require(imported_properties["Source system"] == "outline" &&
              imported_properties["Source page id"] == "doc-1" &&
              imported_properties["Source revision"] == "1" &&
              imported_properties["Source collection"] == "Playbooks" &&
              imported_properties["Source URL"] == "https://saleswiki.raftds.com/doc/enterprise",
          "typed properties should expose the same provenance as the snapshot");

  const auto search = context.host->Search("unique sales phrase");
  bool found = false;
  for (const auto& provider : search) {
    if (provider.provider_id == "cppwiki.search.fts" &&
        provider.response.status == plugins::SearchStatus::kOk) {
      for (const auto& hit : provider.response.hits) {
        if (hit.document_id == "outline-doc-1" && hit.kind == "markdownPage") {
          found = true;
        }
      }
    }
  }
  Require(found, "imported Outline pages should be visible in unified search");

  const auto* surface = context.host->Ui().Surface("cppwiki.connector.outline", "status");
  Require(surface != nullptr && plugins::ValidateSurface(*surface).empty(),
          "the connector should publish a valid status surface");
  Require(plugins::kOutlineConnectorManifest.find("outline-secret-token") == std::string_view::npos,
          "the manifest must not contain credential material");
  const auto state_path = context.data_root / "cppwiki.connector.outline" / "state.json";
  Require(std::filesystem::exists(state_path),
          "the connector should persist its sync state in plugin-data");
  std::string state_text;
  {
    std::ifstream file(state_path);
    state_text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
  }
  Require(state_text.find("outline-secret-token") == std::string::npos,
          "sync state must never contain the credential");
  auto state_json = QJsonDocument::fromJson(QByteArray::fromStdString(state_text)).object();
  Require(state_json.value(QStringLiteral("documents")).toObject().size() == 2,
          "the state file should track imported source documents");
}

void TestSecondSyncIsIncrementalAndUpdatesChangedDocuments() {
  const auto repository = MakeRepository("cppwiki-outline-incremental-test");
  const auto stub = MakeStubWithTwoDocuments();
  TestContext context(repository, stub, "outline-token-value", "incremental");
  Require(context.WaitForInitialSync(), "the first Outline sync should finish");
  Require(context.Status().imported == 2, "the initial import should create two pages");
  {
    std::lock_guard lock(stub->mutex);
    stub->documents[0].revision = "2";
    stub->documents[0].text = "# Enterprise\n\nChanged outline text.";
    stub->documents[0].updated_at = "2026-12-18T10:10:00.000Z";
  }
  const auto document_requests_before = [&] {
    std::lock_guard lock(stub->mutex);
    return stub->document_requests;
  }();
  Require(context.plugin->SyncNow(false), "a second sync should be schedulable");
  Require(context.WaitForDocumentRequestsGreaterThan(document_requests_before),
          "the second sync should list documents");
  Require(WaitUntil([&] { return context.Status().updated == 1; }),
          "the second sync should update only the changed document");
  Require(context.Status().untouched == 1 && context.Status().updated == 1,
          "an unchanged document must not be re-imported");
  const auto loaded = repository->LoadDocument("outline-doc-1");
  Require(loaded.document.has_value() && loaded.document->metadata.content_version == 2,
          "the updated page should advance one content version");
  document::MarkdownPageDocument parsed;
  Require(document::ParseMarkdownPageDocument(loaded.document->raw_snapshot_json, &parsed, nullptr),
          "the updated page should parse");
  Require(parsed.markdown.find("Changed outline text") != std::string::npos &&
              parsed.source.revision == "2",
          "the updated markdown and revision should be stored");
  const auto unchanged = repository->LoadDocument("outline-doc-2");
  Require(unchanged.document.has_value() && unchanged.document->metadata.content_version == 1,
          "an unchanged page should keep its content version");

  const auto request_before_full = [&] {
    std::lock_guard lock(stub->mutex);
    return stub->document_requests;
  }();
  Require(context.plugin->SyncNow(true), "a full reconcile should be schedulable");
  Require(context.WaitForDocumentRequestsGreaterThan(request_before_full),
          "a full reconcile should list documents");
  Require(WaitUntil([&] {
            const auto status = context.Status();
            return status.updated == 2 && status.conflicts == 0;
          }),
          "a full reconcile should re-import both current pages");
}

void TestRemoteDeletionSoftDeletesAndUsesCommandTopic() {
  const auto repository = MakeRepository("cppwiki-outline-delete-test");
  const auto stub = MakeStubWithTwoDocuments();
  TestContext context(repository, stub, "outline-token-value", "delete");
  Require(context.WaitForInitialSync(), "the first Outline sync should finish");
  {
    std::lock_guard lock(stub->mutex);
    stub->documents.erase(stub->documents.begin());
  }
  const auto request_before = [&] {
    std::lock_guard lock(stub->mutex);
    return stub->document_requests;
  }();
  Require(context.host->Bus().Publish("connector.outline.command.v1", "{\"action\":\"sync\"}") > 0,
          "the sync command should be delivered");
  Require(context.WaitForDocumentRequestsGreaterThan(request_before),
          "the command should trigger a sync");
  Require(WaitUntil([&] { return context.Status().removed == 1; }),
          "a remote deletion should soft-delete one local page");
  Require(context.Status().conflicts == 0,
          "a remote deletion of an unchanged imported page should not conflict");
  const auto live_ids = context.access.List("markdownPage");
  Require(std::find(live_ids.begin(), live_ids.end(), "outline-doc-1") == live_ids.end(),
          "the deleted page should leave the live document view");
  const auto trashed = repository->LoadDocument("outline-doc-1");
  Require(trashed.document.has_value() && trashed.document->metadata.trashed_at.has_value() &&
              trashed.document->raw_snapshot_json.find("Unique sales phrase") != std::string::npos,
          "remote deletion should move the page to trash, not hard-delete its content");
}

void TestLocalEditConflictsPreserveTheLocalPageAndDeletionUsesTrash() {
  const auto repository = MakeRepository("cppwiki-outline-conflict-test");
  const auto stub = MakeStubWithTwoDocuments();
  TestContext context(repository, stub, "outline-token-value", "conflict");
  Require(context.WaitForInitialSync(), "the first Outline sync should finish");

  // Simulate a local edit (for example a rename) after the import. The read-only viewer cannot
  // edit content, but the tree/title or a future local-properties flow can change the page.
  auto local = repository->LoadDocument("outline-doc-1");
  Require(local.document.has_value(), "the imported page should be loadable");
  local.document->metadata.title = "Locally edited title";
  local.document->metadata.content_version += 1;
  document::MarkdownPageDocument edited;
  Require(document::ParseMarkdownPageDocument(local.document->raw_snapshot_json, &edited, nullptr),
          "the imported snapshot should parse");
  edited.title = "Locally edited title";
  edited.markdown = "Locally edited body.";
  local.document->raw_snapshot_json = document::SerializeMarkdownPageDocument(edited);
  Require(!repository->SaveDocument(*local.document).error.has_value(),
          "the simulated local edit should save");

  {
    std::lock_guard lock(stub->mutex);
    stub->documents[0].revision = "2";
    stub->documents[0].text = "Remote replacement that must not overwrite the local edit.";
    stub->documents[0].updated_at = "2026-12-18T10:20:00.000Z";
  }
  const auto requests_before_update = [&] {
    std::lock_guard lock(stub->mutex);
    return stub->document_requests;
  }();
  Require(context.plugin->SyncNow(false), "an update sync should be schedulable");
  Require(context.WaitForDocumentRequestsGreaterThan(requests_before_update),
          "the conflict sync should list documents");
  Require(WaitUntil([&] { return context.Status().conflicts == 1; }),
          "a remote update to a locally edited page should be reported as a conflict");
  auto after_conflict = repository->LoadDocument("outline-doc-1");
  Require(after_conflict.document.has_value() &&
              after_conflict.document->metadata.title == "Locally edited title" &&
              after_conflict.document->raw_snapshot_json.find("Locally edited body") !=
                  std::string::npos,
          "the connector must not overwrite a locally edited page");

  // A remote deletion is still applied, but only as a soft delete; the local edit's title and
  // body remain in the trashed document and are recoverable.
  {
    std::lock_guard lock(stub->mutex);
    stub->documents.erase(stub->documents.begin());
  }
  const auto requests_before_delete = [&] {
    std::lock_guard lock(stub->mutex);
    return stub->document_requests;
  }();
  Require(context.plugin->SyncNow(false), "a deletion sync should be schedulable");
  Require(context.WaitForDocumentRequestsGreaterThan(requests_before_delete),
          "the deletion sync should list documents");
  Require(WaitUntil([&] { return context.Status().removed == 1; }),
          "a remote deletion should soft-delete the local page");
  const auto trashed = repository->LoadDocument("outline-doc-1");
  Require(trashed.document.has_value() && trashed.document->metadata.trashed_at.has_value() &&
              trashed.document->metadata.title == "Locally edited title" &&
              trashed.document->raw_snapshot_json.find("Locally edited body") != std::string::npos,
          "remote deletion must preserve local edits in the recoverable trash");
}

void TestCredentialAndNetworkFailuresAreUserReadable() {
  const auto repository = MakeRepository("cppwiki-outline-failure-test");
  const auto stub = MakeStubWithTwoDocuments();
  TestContext missing_token(repository, stub, std::nullopt, "missing-token");
  Require(
      WaitUntil([&] { return missing_token.Status().state == plugins::ConnectorState::kError; }),
      "a missing token should surface an error status");
  Require(missing_token.Status().message.find("credential") != std::string::npos,
          "the token failure should be user-readable");
  {
    std::lock_guard lock(stub->mutex);
    Require(stub->requests == 0, "a missing token should stop before touching the network");
  }

  const auto stub_retry = MakeStubWithTwoDocuments();
  {
    std::lock_guard lock(stub_retry->mutex);
    stub_retry->fail_next = 1;
  }
  TestContext retry(repository, stub_retry, "outline-token-value", "retry");
  Require(retry.WaitForInitialSync(), "a transient network failure should be retried");
  Require(retry.Status().state == plugins::ConnectorState::kIdle && retry.Status().imported == 2,
          "a successful retry should import both pages");

  const auto stub_auth = MakeStubWithTwoDocuments();
  {
    std::lock_guard lock(stub_auth->mutex);
    stub_auth->forced_status = 401;
  }
  TestContext auth(repository, stub_auth, "expired-token", "auth");
  Require(WaitUntil([&] { return auth.Status().state == plugins::ConnectorState::kError; }),
          "an expired token should surface an error status");
  Require(auth.Status().message.find("authentication") != std::string::npos,
          "an HTTP 401 should be reported as an authentication failure");
}

void TestStoppingLeavesNoScheduledWork() {
  const auto repository = MakeRepository("cppwiki-outline-stop-test");
  const auto stub = MakeStubWithTwoDocuments();
  TestContext context(repository, stub, "outline-token-value", "stop");
  Require(context.WaitForInitialSync(), "the first Outline sync should finish");
  context.plugin->Stop();
  Require(!context.plugin->SyncNow(false), "a stopped connector should not schedule new sync work");
  int requests_after_stop = 0;
  {
    std::lock_guard lock(stub->mutex);
    requests_after_stop = stub->requests;
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  {
    std::lock_guard lock(stub->mutex);
    Require(stub->requests == requests_after_stop,
            "no periodic or queued sync work should run after stop");
  }
}

}  // namespace

int main(int argc, char** argv) {
  QCoreApplication application(argc, argv);
  TestManifestAndHostInterface();
  TestFirstSyncCreatesReadOnlyPagesAndSearchFindsThem();
  TestSecondSyncIsIncrementalAndUpdatesChangedDocuments();
  TestRemoteDeletionSoftDeletesAndUsesCommandTopic();
  TestLocalEditConflictsPreserveTheLocalPageAndDeletionUsesTrash();
  TestCredentialAndNetworkFailuresAreUserReadable();
  TestStoppingLeavesNoScheduledWork();
  std::cout << "Outline connector tests passed\n";
  return EXIT_SUCCESS;
}
