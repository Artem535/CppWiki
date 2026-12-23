#include "plugins/outline_connector/outline_connector_plugin.h"

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QMetaObject>
#include <QObject>
#include <QSaveFile>
#include <QString>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "document/markdown_page_schema.h"
#include "plugins/api/services.h"
#include "plugins/host.h"

namespace cppwiki::plugins {
namespace {

constexpr std::string_view kStatusTopic = "connector.outline.status.v1";
constexpr std::string_view kCommandTopic = "connector.outline.command.v1";
constexpr int kDefaultSyncIntervalSeconds = 3600;
constexpr int kPageLimit = 100;
constexpr int kMaxPages = 1000;
constexpr int kMaxAttempts = 3;
constexpr std::string_view kMarkdownPageKind = "markdownPage";

auto QStr(std::string_view value) -> QString {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

auto Now() -> std::string {
  return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString();
}

struct LocalStateDocument {
  std::string local_id;
  std::string revision;
  std::string title;
  std::string collection_id;
  std::string collection_name;
  std::int64_t local_content_version = 0;
};

struct ConnectorSyncState {
  int schema_version = 1;
  std::string cursor;
  std::map<std::string, LocalStateDocument> documents;
};

struct RemoteDocument {
  std::string id;
  std::string title;
  std::string markdown;
  std::string url;
  std::string collection_id;
  std::string collection_name;
  std::string revision;
  std::string updated_at;
};

auto ParseState(const QJsonObject& root, ConnectorSyncState* state) -> bool {
  if (root.value(QStringLiteral("schema_version")).toInteger() != 1) {
    return false;
  }
  state->cursor = root.value(QStringLiteral("cursor")).toString().toStdString();
  const auto documents = root.value(QStringLiteral("documents"));
  if (!documents.isUndefined() && !documents.isObject()) {
    return false;
  }
  state->documents.clear();
  if (documents.isObject()) {
    const auto object = documents.toObject();
    for (auto it = object.begin(); it != object.end(); ++it) {
      if (!it.value().isObject()) {
        return false;
      }
      const auto value = it.value().toObject();
      LocalStateDocument document;
      document.local_id = value.value(QStringLiteral("local_id")).toString().toStdString();
      document.revision = value.value(QStringLiteral("revision")).toString().toStdString();
      document.title = value.value(QStringLiteral("title")).toString().toStdString();
      document.collection_id =
          value.value(QStringLiteral("collection_id")).toString().toStdString();
      document.collection_name =
          value.value(QStringLiteral("collection_name")).toString().toStdString();
      document.local_content_version =
          value.value(QStringLiteral("local_content_version")).toInteger();
      if (document.local_id.empty()) {
        return false;
      }
      state->documents.emplace(it.key().toStdString(), std::move(document));
    }
  }
  return true;
}

auto MakeStateJson(const ConnectorSyncState& state) -> QJsonObject {
  QJsonObject documents;
  for (const auto& [source_id, document] : state.documents) {
    documents.insert(QStr(source_id),
                     QJsonObject{
                         {QStringLiteral("local_id"), QStr(document.local_id)},
                         {QStringLiteral("revision"), QStr(document.revision)},
                         {QStringLiteral("title"), QStr(document.title)},
                         {QStringLiteral("collection_id"), QStr(document.collection_id)},
                         {QStringLiteral("collection_name"), QStr(document.collection_name)},
                         {QStringLiteral("local_content_version"),
                          static_cast<qint64>(document.local_content_version)},
                     });
  }
  return QJsonObject{
      {QStringLiteral("schema_version"), 1},
      {QStringLiteral("cursor"), QStr(state.cursor)},
      {QStringLiteral("documents"), documents},
  };
}

auto MakeLocalId(const std::string& source_id) -> std::string {
  return "outline-" + source_id;
}

struct OutlineApiError {
  std::string message;
};

}  // namespace

class OutlineConnectorWorker final : public QObject {
 public:
  using SyncCallback = std::function<void(bool)>;
  using IntervalCallback = std::function<int()>;

  OutlineConnectorWorker(SyncCallback sync, IntervalCallback interval)
      : sync_(std::move(sync)), interval_(std::move(interval)) {}

  void Begin() {
    timer_ = new QTimer(this);
    const auto seconds = std::max(1, interval_());
    timer_->setInterval(seconds * 1000);
    QObject::connect(timer_, &QTimer::timeout, this, [this] { sync_(false); });
    timer_->start();
    // Initial sync without delaying the host's start path.
    QTimer::singleShot(0, this, [this] { sync_(false); });
  }

  void RequestSync(bool full_reconcile) {
    sync_(full_reconcile);
  }

  void Stop() {
    if (timer_ != nullptr) {
      timer_->stop();
      timer_->deleteLater();
      timer_ = nullptr;
    }
  }

 private:
  SyncCallback sync_;
  IntervalCallback interval_;
  QTimer* timer_ = nullptr;
};

struct OutlineConnectorPlugin::State {
  IPluginContext* context = nullptr;
  QThread* thread = nullptr;
  QObject* worker = nullptr;
  std::uint64_t command_subscription = 0;
  std::mutex mutex;
  std::atomic<bool> stopping{false};
  std::atomic<bool> syncing{false};
  ConnectorStatus status;

  auto SettingsValue(std::string_view key) -> std::string {
    if (context == nullptr) {
      return {};
    }
    const auto value = context->Settings().Get(key);
    return value.value_or(std::string{});
  }

  auto SyncIntervalSeconds() -> int {
    const auto value = SettingsValue("sync_interval_seconds");
    if (value.empty()) {
      return kDefaultSyncIntervalSeconds;
    }
    try {
      return std::max(1, std::stoi(value));
    } catch (...) {
      return kDefaultSyncIntervalSeconds;
    }
  }

  auto TargetWorkspace() -> std::string {
    auto value = SettingsValue("workspace_id");
    return value.empty() ? std::string(kOutlineWorkspaceDefault) : value;
  }

  auto BaseUrl() -> std::string {
    auto value = SettingsValue("base_url");
    if (value.empty()) {
      value = std::string(kOutlineBaseUrlDefault);
    }
    while (!value.empty() && value.back() == '/') {
      value.pop_back();
    }
    return value;
  }

  auto AllowedCollections() -> std::vector<std::string> {
    std::vector<std::string> result;
    const auto value = SettingsValue("collections");
    std::string current;
    for (const auto ch : value) {
      if (ch == ',') {
        if (!current.empty()) {
          result.push_back(current);
          current.clear();
        }
      } else if (ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r') {
        current.push_back(ch);
      }
    }
    if (!current.empty()) {
      result.push_back(current);
    }
    return result;
  }

  auto FetchApi(const std::string& base_url, const std::string& token, const std::string& method,
                const QJsonObject& payload, std::string* error) -> std::optional<QJsonObject> {
    const auto url = base_url + "/api/" + method;
    const auto body = QJsonDocument(payload).toJson(QJsonDocument::Compact).toStdString();
    for (int attempt = 0; attempt < kMaxAttempts; ++attempt) {
      if (stopping.load()) {
        *error = "Outline sync was cancelled.";
        return std::nullopt;
      }
      NetworkRequest request;
      request.url = url;
      request.method = "POST";
      request.body = body;
      request.headers["Content-Type"] = "application/json";
      request.headers["Accept"] = "application/json";
      request.headers["Authorization"] = "Bearer " + token;
      const auto response = context->Network().Request(request);
      const auto retryable =
          response.status == 0 || response.status == 429 || response.status >= 500;
      if (!response.error.empty() && response.status == 0) {
        if (attempt + 1 < kMaxAttempts) {
          std::this_thread::sleep_for(std::chrono::milliseconds(100));
          continue;
        }
        *error = "Could not reach Outline: " + response.error;
        return std::nullopt;
      }
      if (response.status != 200) {
        if (retryable && attempt + 1 < kMaxAttempts) {
          std::this_thread::sleep_for(std::chrono::milliseconds(100));
          continue;
        }
        if (response.status == 401 || response.status == 403) {
          *error = "Outline authentication failed. Check the Outline token.";
        } else if (response.status == 429) {
          *error = "Outline rate limited the request.";
        } else {
          *error = "Outline API returned HTTP " + std::to_string(response.status) + ".";
        }
        return std::nullopt;
      }
      const auto document = QJsonDocument::fromJson(
          QByteArray(response.body.data(), static_cast<qsizetype>(response.body.size())));
      if (!document.isObject()) {
        *error = "Outline returned an invalid JSON response.";
        return std::nullopt;
      }
      return document.object();
    }
    *error = "Outline sync failed after retries.";
    return std::nullopt;
  }

  auto FetchCollections(const std::string& base_url, const std::string& token, std::string* error)
      -> std::optional<std::map<std::string, std::string>> {
    std::map<std::string, std::string> names;
    for (int page = 0; page < kMaxPages; ++page) {
      const auto offset = page * kPageLimit;
      const auto document = FetchApi(
          base_url, token, "collections.list",
          QJsonObject{{QStringLiteral("limit"), kPageLimit}, {QStringLiteral("offset"), offset}},
          error);
      if (!document) {
        return std::nullopt;
      }
      const auto batch = document->value(QStringLiteral("data")).toArray();
      for (const auto& value : batch) {
        const auto collection = value.toObject();
        const auto id = collection.value(QStringLiteral("id")).toString().toStdString();
        if (!id.empty()) {
          names[id] = collection.value(QStringLiteral("name")).toString().toStdString();
        }
      }
      const auto total = document->value(QStringLiteral("pagination"))
                             .toObject()
                             .value(QStringLiteral("total"))
                             .toInt();
      if (batch.isEmpty() || (total > 0 && offset + batch.size() >= total) ||
          (total <= 0 && batch.size() < kPageLimit)) {
        break;
      }
    }
    return names;
  }

  auto FetchDocuments(const std::string& base_url, const std::string& token,
                      const std::vector<std::string>& allowlist, std::string* error)
      -> std::optional<std::vector<RemoteDocument>> {
    std::vector<RemoteDocument> documents;
    for (int page = 0; page < kMaxPages; ++page) {
      const auto offset = page * kPageLimit;
      const auto document = FetchApi(base_url, token, "documents.list",
                                     QJsonObject{
                                         {QStringLiteral("limit"), kPageLimit},
                                         {QStringLiteral("offset"), offset},
                                         {QStringLiteral("sort"), QStringLiteral("updatedAt")},
                                         {QStringLiteral("direction"), QStringLiteral("DESC")},
                                     },
                                     error);
      if (!document) {
        return std::nullopt;
      }
      const auto batch = document->value(QStringLiteral("data")).toArray();
      for (const auto& value : batch) {
        const auto object = value.toObject();
        const auto archived = object.value(QStringLiteral("archivedAt"));
        if (!archived.isUndefined() && !archived.isNull()) {
          continue;
        }
        const auto deleted = object.value(QStringLiteral("deletedAt"));
        if (!deleted.isUndefined() && !deleted.isNull()) {
          continue;
        }
        const auto text = object.value(QStringLiteral("text")).toString();
        if (text.trimmed().isEmpty()) {
          continue;
        }
        const auto collection_id =
            object.value(QStringLiteral("collectionId")).toString().toStdString();
        if (!allowlist.empty() &&
            std::find(allowlist.begin(), allowlist.end(), collection_id) == allowlist.end()) {
          continue;
        }
        RemoteDocument remote;
        remote.id = object.value(QStringLiteral("id")).toString().toStdString();
        if (remote.id.empty()) {
          continue;
        }
        remote.title = object.value(QStringLiteral("title")).toString().toStdString();
        if (remote.title.empty()) {
          remote.title = remote.id;
        }
        remote.markdown = text.toStdString();
        const auto raw_url = object.value(QStringLiteral("url")).toString();
        remote.url = QUrl(QStr(base_url) + QStringLiteral("/"))
                         .resolved(QUrl(raw_url))
                         .toString()
                         .toStdString();
        remote.collection_id = collection_id;
        remote.revision = object.value(QStringLiteral("revision")).isDouble()
                              ? std::to_string(object.value(QStringLiteral("revision")).toInteger())
                              : object.value(QStringLiteral("revision")).toString().toStdString();
        remote.updated_at = object.value(QStringLiteral("updatedAt")).toString().toStdString();
        documents.push_back(std::move(remote));
      }
      const auto total = document->value(QStringLiteral("pagination"))
                             .toObject()
                             .value(QStringLiteral("total"))
                             .toInt();
      if (batch.isEmpty() || (total > 0 && offset + batch.size() >= total) ||
          (total <= 0 && batch.size() < kPageLimit)) {
        break;
      }
    }
    return documents;
  }

  auto ReadStateFile(const std::filesystem::path& path, ConnectorSyncState* state,
                     std::string* error) -> bool {
    if (!std::filesystem::exists(path)) {
      return true;
    }
    QFile file(QString::fromStdString(path.string()));
    if (!file.open(QIODevice::ReadOnly)) {
      *error = "Could not read the Outline connector state.";
      return false;
    }
    const auto document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject() || !ParseState(document.object(), state)) {
      *error = "The Outline connector state is invalid.";
      return false;
    }
    return true;
  }

  auto RebuildStateFromLocal(const std::string& workspace_id) -> ConnectorSyncState {
    ConnectorSyncState state;
    if (context == nullptr) {
      return state;
    }
    const auto entries = context->Documents().ListDocuments();
    for (const auto& entry : entries) {
      if (entry.kind != kMarkdownPageKind || entry.workspace_id != workspace_id) {
        continue;
      }
      const auto body = context->Documents().Read(kMarkdownPageKind, entry.id);
      if (!body) {
        continue;
      }
      document::MarkdownPageDocument page;
      if (!document::ParseMarkdownPageDocument(*body, &page, nullptr) ||
          page.source.system != "outline" || page.source.document_id.empty()) {
        continue;
      }
      LocalStateDocument local;
      local.local_id = entry.id;
      local.revision = page.source.revision;
      local.title = page.title;
      local.collection_id = page.source.collection_id;
      local.collection_name = page.source.collection_name;
      local.local_content_version = entry.content_version;
      state.documents[page.source.document_id] = std::move(local);
      if (state.cursor < page.source.updated_at) {
        state.cursor = page.source.updated_at;
      }
    }
    return state;
  }

  auto WriteStateFile(const std::filesystem::path& path, const ConnectorSyncState& state) -> bool {
    QSaveFile file(QString::fromStdString(path.string()));
    if (!file.open(QIODevice::WriteOnly)) {
      return false;
    }
    file.write(QJsonDocument(MakeStateJson(state)).toJson(QJsonDocument::Compact));
    return file.commit();
  }

  void PublishStatus() {
    ConnectorStatus snapshot;
    {
      std::lock_guard lock(mutex);
      snapshot = status;
    }
    if (context == nullptr) {
      return;
    }
    const auto state_text = [&snapshot] {
      switch (snapshot.state) {
        case ConnectorState::kIdle:
          return "Idle";
        case ConnectorState::kSyncing:
          return "Syncing";
        case ConnectorState::kError:
          return "Error";
      }
      return "Error";
    }();
    QJsonObject payload{
        {QStringLiteral("state"), QString::fromLatin1(state_text)},
        {QStringLiteral("message"), QStr(snapshot.message)},
        {QStringLiteral("cursor"), QStr(snapshot.cursor)},
        {QStringLiteral("last_synced_at"), QStr(snapshot.last_synced_at)},
        {QStringLiteral("imported"), static_cast<qint64>(snapshot.imported)},
        {QStringLiteral("updated"), static_cast<qint64>(snapshot.updated)},
        {QStringLiteral("untouched"), static_cast<qint64>(snapshot.untouched)},
        {QStringLiteral("removed"), static_cast<qint64>(snapshot.removed)},
        {QStringLiteral("conflicts"), static_cast<qint64>(snapshot.conflicts)},
    };
    context->Events().Publish(kStatusTopic,
                              QJsonDocument(payload).toJson(QJsonDocument::Compact).toStdString());

    SurfaceNode root;
    root.type = "panel";
    root.title = "Outline";
    SurfaceNode heading;
    heading.type = "text";
    heading.text = std::string("Outline connector: ") + state_text;
    root.children.push_back(std::move(heading));
    SurfaceNode details;
    details.type = "key-value";
    details.key_values.emplace_back("Message", snapshot.message.empty() ? "—" : snapshot.message);
    details.key_values.emplace_back("Cursor", snapshot.cursor.empty() ? "—" : snapshot.cursor);
    details.key_values.emplace_back(
        "Last synced", snapshot.last_synced_at.empty() ? "—" : snapshot.last_synced_at);
    details.key_values.emplace_back(
        "Imported / updated / untouched / removed / conflicts",
        std::to_string(snapshot.imported) + " / " + std::to_string(snapshot.updated) + " / " +
            std::to_string(snapshot.untouched) + " / " + std::to_string(snapshot.removed) + " / " +
            std::to_string(snapshot.conflicts));
    root.children.push_back(std::move(details));
    context->Ui().UpdateSurface("status", root);
  }

  void SetStatus(ConnectorState state, const std::string& message, const std::string& cursor = {},
                 const std::string& last_synced_at = {}) {
    {
      std::lock_guard lock(mutex);
      status.state = state;
      status.message = message;
      if (!cursor.empty()) {
        status.cursor = cursor;
      }
      if (!last_synced_at.empty()) {
        status.last_synced_at = last_synced_at;
      }
    }
    PublishStatus();
  }

  void SetError(const std::string& message) {
    {
      std::lock_guard lock(mutex);
      status.state = ConnectorState::kError;
      status.message = message;
    }
    PublishStatus();
  }

  void SyncOnWorker(bool full_reconcile) {
    if (context == nullptr || stopping.load() || syncing.exchange(true)) {
      return;
    }
    {
      std::lock_guard lock(mutex);
      status.state = ConnectorState::kSyncing;
      status.message = "Syncing Outline...";
    }
    PublishStatus();

    const auto fail = [this](const std::string& message) {
      SetError(message);
      syncing.store(false);
    };

    const auto base_url = BaseUrl();
    const auto workspace_id = TargetWorkspace();
    const auto allowlist = AllowedCollections();
    const auto token_value = context->Credentials().Acquire(kOutlineCredentialId);
    if (!token_value || token_value->empty()) {
      fail("Outline credential is not configured.");
      return;
    }
    const auto token = *token_value;

    std::string error;
    const auto collections = FetchCollections(base_url, token, &error);
    if (!collections) {
      fail(error);
      return;
    }
    const auto remote_documents = FetchDocuments(base_url, token, allowlist, &error);
    if (!remote_documents) {
      fail(error);
      return;
    }

    const auto root = context->Storage().Root();
    if (root.empty()) {
      fail("Outline plugin storage is not available.");
      return;
    }
    std::error_code filesystem_error;
    std::filesystem::create_directories(root, filesystem_error);
    const auto state_path = root / "state.json";
    ConnectorSyncState sync_state;
    if (!ReadStateFile(state_path, &sync_state, &error)) {
      fail(error);
      return;
    }
    if (!std::filesystem::exists(state_path)) {
      sync_state = RebuildStateFromLocal(workspace_id);
    }

    const auto local_entries = context->Documents().ListDocuments();
    std::map<std::string, DocumentAccessEntry> local_by_id;
    for (const auto& entry : local_entries) {
      if (entry.kind == kMarkdownPageKind && entry.workspace_id == workspace_id) {
        local_by_id.emplace(entry.id, entry);
      }
    }

    std::map<std::string, RemoteDocument> active;
    for (const auto& remote : *remote_documents) {
      active.emplace(remote.id, remote);
    }

    std::size_t imported = 0;
    std::size_t updated = 0;
    std::size_t untouched = 0;
    std::size_t removed = 0;
    std::size_t conflicts = 0;

    const auto fill_properties = [&collections](const RemoteDocument& remote,
                                                const document::MarkdownPageDocument& page,
                                                DocumentWrite* write) {
      write->properties[std::string(document::kMarkdownPageSourceSystemProperty)] = "outline";
      write->properties[std::string(document::kMarkdownPageSourceUrlProperty)] = remote.url;
      write->properties[std::string(document::kMarkdownPageSourceCollectionProperty)] =
          page.source.collection_name;
      write->properties[std::string(document::kMarkdownPageSourceDocumentProperty)] = remote.id;
      write->properties[std::string(document::kMarkdownPageSourceRevisionProperty)] =
          remote.revision;
      write->properties[std::string(document::kMarkdownPageSourceUpdatedAtProperty)] =
          remote.updated_at;
      (void)collections;
    };

    for (const auto& [source_id, remote] : active) {
      const auto local_id = sync_state.documents.contains(source_id)
                                ? sync_state.documents[source_id].local_id
                                : MakeLocalId(source_id);
      const auto local_it = local_by_id.find(local_id);
      const auto state_it = sync_state.documents.find(source_id);
      const auto remote_changed = full_reconcile || state_it == sync_state.documents.end() ||
                                  state_it->second.revision != remote.revision;
      const bool local_modified =
          state_it != sync_state.documents.end() && local_it != local_by_id.end() &&
          (local_it->second.content_version != state_it->second.local_content_version ||
           local_it->second.title != state_it->second.title);

      if (local_it == local_by_id.end()) {
        if (state_it != sync_state.documents.end()) {
          // The local page was removed/trashed by the user; respect that local decision and do
          // not silently re-import it while the same source revision is still remote.
          ++untouched;
          continue;
        }
        if (local_id.empty()) {
          ++conflicts;
          continue;
        }
        document::MarkdownPageDocument page;
        page.title = remote.title;
        page.markdown = remote.markdown;
        page.source.system = "outline";
        page.source.base_url = base_url;
        page.source.collection_id = remote.collection_id;
        page.source.collection_name = collections->contains(remote.collection_id)
                                          ? collections->at(remote.collection_id)
                                          : remote.collection_id;
        page.source.document_id = remote.id;
        page.source.url = remote.url;
        page.source.revision = remote.revision;
        page.source.updated_at = remote.updated_at;
        const auto body = document::SerializeMarkdownPageDocument(page);
        DocumentWrite write;
        write.id = local_id;
        write.kind = std::string(kMarkdownPageKind);
        write.title = remote.title;
        write.workspace_id = workspace_id;
        write.body = body.toStdString();
        write.updated_by = std::string(kOutlineConnectorPluginId);
        fill_properties(remote, page, &write);
        if (!context->Documents().Save(write)) {
          ++conflicts;
          continue;
        }
        LocalStateDocument saved;
        saved.local_id = local_id;
        saved.revision = remote.revision;
        saved.title = remote.title;
        saved.collection_id = remote.collection_id;
        saved.collection_name = page.source.collection_name;
        saved.local_content_version = 1;
        sync_state.documents[source_id] = std::move(saved);
        ++imported;
        continue;
      }

      if (state_it == sync_state.documents.end()) {
        // An untracked markdown page occupies the deterministic id. Never overwrite it; report
        // it as a conflict so the user can resolve it.
        ++conflicts;
        continue;
      }
      if (!remote_changed) {
        ++untouched;
        continue;
      }
      if (local_modified) {
        ++conflicts;
        continue;
      }
      document::MarkdownPageDocument page;
      page.title = remote.title;
      page.markdown = remote.markdown;
      page.source.system = "outline";
      page.source.base_url = base_url;
      page.source.collection_id = remote.collection_id;
      page.source.collection_name = collections->contains(remote.collection_id)
                                        ? collections->at(remote.collection_id)
                                        : remote.collection_id;
      page.source.document_id = remote.id;
      page.source.url = remote.url;
      page.source.revision = remote.revision;
      page.source.updated_at = remote.updated_at;
      const auto body = document::SerializeMarkdownPageDocument(page);
      DocumentWrite write;
      write.id = local_id;
      write.kind = std::string(kMarkdownPageKind);
      write.title = remote.title;
      write.workspace_id = workspace_id;
      write.body = body.toStdString();
      write.expected_content_version = local_it->second.content_version;
      write.updated_by = std::string(kOutlineConnectorPluginId);
      fill_properties(remote, page, &write);
      if (!context->Documents().Save(write)) {
        ++conflicts;
        continue;
      }
      auto& saved = sync_state.documents[source_id];
      saved.revision = remote.revision;
      saved.title = remote.title;
      saved.collection_id = remote.collection_id;
      saved.collection_name = page.source.collection_name;
      saved.local_content_version = local_it->second.content_version + 1;
      ++updated;
    }

    for (auto it = sync_state.documents.begin(); it != sync_state.documents.end();) {
      if (active.contains(it->first)) {
        ++it;
        continue;
      }
      if (local_by_id.contains(it->second.local_id)) {
        if (context->Documents().Trash(kMarkdownPageKind, it->second.local_id)) {
          ++removed;
        } else {
          ++conflicts;
        }
      }
      it = sync_state.documents.erase(it);
    }

    auto cursor = sync_state.cursor;
    for (const auto& [id, remote] : active) {
      (void)id;
      if (remote.updated_at > cursor) {
        cursor = remote.updated_at;
      }
    }
    sync_state.cursor = cursor;
    if (!WriteStateFile(state_path, sync_state)) {
      fail("Could not write the Outline connector state.");
      return;
    }

    const auto message = "Synced " + std::to_string(active.size()) +
                         " Outline page(s): " + std::to_string(imported) + " imported, " +
                         std::to_string(updated) + " updated, " + std::to_string(removed) +
                         " removed, " + std::to_string(conflicts) + " conflict(s).";
    {
      std::lock_guard lock(mutex);
      status.state = ConnectorState::kIdle;
      status.message = message;
      status.cursor = cursor;
      status.last_synced_at = Now();
      status.imported = imported;
      status.updated = updated;
      status.untouched = untouched;
      status.removed = removed;
      status.conflicts = conflicts;
    }
    PublishStatus();
    syncing.store(false);
  }

  void HandleCommand(std::string_view payload) {
    const auto document =
        QJsonDocument::fromJson(QByteArray(payload.data(), static_cast<qsizetype>(payload.size())));
    if (!document.isObject()) {
      return;
    }
    const auto object = document.object();
    const auto action = object.value(QStringLiteral("action")).toString().toStdString();
    if (action == "sync" || action == "full_sync") {
      const bool full = action == "full_sync" || object.value(QStringLiteral("full")).toBool(false);
      SyncRequest(full);
    }
  }

  auto SyncRequest(bool full_reconcile) -> bool {
    QThread* thread = nullptr;
    QObject* worker = nullptr;
    {
      std::lock_guard lock(mutex);
      thread = this->thread;
      worker = this->worker;
    }
    if (thread == nullptr || worker == nullptr || stopping.load()) {
      return false;
    }
    QMetaObject::invokeMethod(
        worker,
        [worker, full_reconcile] {
          static_cast<OutlineConnectorWorker*>(worker)->RequestSync(full_reconcile);
        },
        Qt::QueuedConnection);
    return true;
  }

  auto Start(IPluginContext& plugin_context) -> bool {
    {
      std::lock_guard lock(mutex);
      if (context != nullptr) {
        return true;
      }
      context = &plugin_context;
      stopping.store(false);
    }
    command_subscription = context->Events().Subscribe(
        kCommandTopic, [this](std::string_view payload) { HandleCommand(payload); });
    if (command_subscription == 0) {
      std::lock_guard lock(mutex);
      context = nullptr;
      return false;
    }

    {
      std::lock_guard lock(mutex);
      status = ConnectorStatus{};
      status.message = "Waiting for the first Outline sync.";
    }
    PublishStatus();

    auto* thread = new QThread();
    auto* worker = new OutlineConnectorWorker([this](bool full) { SyncOnWorker(full); },
                                              [this] { return SyncIntervalSeconds(); });
    worker->moveToThread(thread);
    QObject::connect(thread, &QThread::finished, worker, &QObject::deleteLater);
    thread->start();
    QMetaObject::invokeMethod(
        worker, [worker] { static_cast<OutlineConnectorWorker*>(worker)->Begin(); },
        Qt::QueuedConnection);
    {
      std::lock_guard lock(mutex);
      this->thread = thread;
      this->worker = worker;
    }
    return true;
  }

  void Stop() {
    if (context == nullptr) {
      return;
    }
    stopping.store(true);
    if (command_subscription != 0) {
      context->Events().Unsubscribe(command_subscription);
      command_subscription = 0;
    }
    QThread* thread = nullptr;
    QObject* worker = nullptr;
    {
      std::lock_guard lock(mutex);
      thread = this->thread;
      worker = this->worker;
      this->thread = nullptr;
      this->worker = nullptr;
    }
    if (thread != nullptr) {
      if (worker != nullptr) {
        QMetaObject::invokeMethod(
            worker, [worker] { static_cast<OutlineConnectorWorker*>(worker)->Stop(); },
            Qt::BlockingQueuedConnection);
      }
      thread->quit();
      thread->wait();
      delete thread;
    }
    {
      std::lock_guard lock(mutex);
      context = nullptr;
    }
  }
};

OutlineConnectorPlugin::OutlineConnectorPlugin() : state_(std::make_shared<State>()) {}

OutlineConnectorPlugin::~OutlineConnectorPlugin() {
  Stop();
}

auto OutlineConnectorPlugin::Start(IPluginContext& context) -> bool {
  return state_->Start(context);
}

void OutlineConnectorPlugin::Stop() {
  state_->Stop();
}

auto OutlineConnectorPlugin::SyncNow(bool full_reconcile) -> bool {
  return state_->SyncRequest(full_reconcile);
}

auto OutlineConnectorPlugin::Status() const -> ConnectorStatus {
  std::lock_guard lock(state_->mutex);
  return state_->status;
}

auto RegisterOutlineConnectorPlugin(PluginHost& host) -> std::string {
  return host.Register(
      kOutlineConnectorManifest, PluginTier::kNative,
      []() -> std::unique_ptr<IPlugin> { return std::make_unique<OutlineConnectorPlugin>(); });
}

}  // namespace cppwiki::plugins
