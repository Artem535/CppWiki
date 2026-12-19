#include <spdlog/spdlog.h>

#include <QJsonArray>
#include <QJsonObject>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "document/block_note_snapshot.h"
#include "document/meeting_document_schema.h"
#include "meeting/meeting_recorder.h"
#include "plugins/executor.h"
#include "plugins/host.h"
#include "plugins/search_fts/wiki_fts_plugin.h"
#include "storage/cblite_document_repository.h"
#include "storage/document_access.h"
#include "sync/sync_bootstrap.h"

namespace {

auto Require(bool condition, std::string_view message) -> void {
  if (!condition) {
    spdlog::error("FAIL: {}", message);
    std::exit(EXIT_FAILURE);
  }
}

auto WaitUntil(const std::function<bool()>& predicate, int attempts = 40,
               std::chrono::milliseconds delay = std::chrono::milliseconds(50)) -> bool {
  for (int attempt = 0; attempt < attempts; ++attempt) {
    if (predicate()) {
      return true;
    }
    std::this_thread::sleep_for(delay);
  }
  return false;
}

auto TestCbliteRepositorySaveLoad() -> void {
  const auto test_directory =
      std::filesystem::temp_directory_path() / "cppwiki-cblite-test" / "nested" / "database";
  std::filesystem::remove_all(test_directory);

  cppwiki::storage::CbliteDocumentRepositoryOptions options{
      .database_directory = test_directory,
      .database_name = "test_wiki_db",
  };

  {
    cppwiki::storage::CbliteDocumentRepository repository(options);

    cppwiki::storage::DocumentRecord original_document{
        .metadata =
            {
                .id = "page-123",
                .schema_version = cppwiki::document::SchemaVersion::kV1,
                .title = "Test Page",
                .workspace_id = "engineering",
                .parent_id = std::make_optional<std::string>("parent-page"),
                .sort_order = 42,
                .created_at = "2026-06-16T08:00:00.000Z",
                .updated_at = "2026-06-16T08:01:00.000Z",
                .created_by = "creator",
                .updated_by = "editor",
                .content_version = 5,
            },
        .snapshot =
            {
                .id = std::string("page-123"),
                .schema_version = 1,
                .title = std::string("Test Page"),
                .blocks =
                    std::vector<cppwiki::document::BlockNoteBlockSnapshot>{
                        {
                            .id = std::string("block-1"),
                            .type = std::string("paragraph"),
                            .content = std::make_optional(rfl::Generic("Hello from CBLite!")),
                            .props = std::nullopt,
                            .checked = std::nullopt,
                            .children = std::nullopt,
                        },
                    },
            },
        .raw_snapshot_json =
            R"({"id":"page-123","schema_version":1,"title":"Test Page","blocks":[{"id":"block-1","type":"paragraph","content":"Hello from CBLite!"}]})",
    };

    const auto save_result = repository.SaveDocument(original_document);
    if (save_result.error) {
      spdlog::error("Save failed: {}", save_result.error->message);
      std::exit(EXIT_FAILURE);
    }

    const auto load_result = repository.LoadDocument("page-123");
    if (!load_result.document) {
      spdlog::error("Load failed: {}",
                    load_result.error ? load_result.error->message : "Unknown error");
      std::exit(EXIT_FAILURE);
    }

    const auto& loaded = *load_result.document;
    if (loaded.metadata.id != "page-123") {
      spdlog::error("ID mismatch: expected page-123, got {}", loaded.metadata.id);
      std::exit(EXIT_FAILURE);
    }
    if (loaded.metadata.title != "Test Page") {
      spdlog::error("Title mismatch: expected 'Test Page', got {}", loaded.metadata.title);
      std::exit(EXIT_FAILURE);
    }
    Require(loaded.metadata.parent_id == std::make_optional<std::string>("parent-page"),
            "Loaded CBLite parent id should match");
    Require(loaded.metadata.workspace_id == "engineering",
            "Loaded CBLite workspace id should match");
    Require(loaded.metadata.sort_order == 42, "Loaded CBLite sort order should match");
    Require(loaded.metadata.created_by == "creator", "Loaded CBLite created_by should match");
    Require(loaded.metadata.updated_by == "editor", "Loaded CBLite updated_by should match");
    Require(loaded.metadata.content_version == 5, "Loaded CBLite content_version should match");
    if (loaded.raw_snapshot_json != original_document.raw_snapshot_json) {
      spdlog::error("JSON mismatch");
      std::exit(EXIT_FAILURE);
    }

    const auto list_result = repository.ListDocuments();
    if (list_result.error) {
      spdlog::error("List failed: {}", list_result.error->message);
      std::exit(EXIT_FAILURE);
    }
    Require(list_result.documents.size() == 1, "CBLite list should include saved document");
    Require(list_result.documents.front().id == "page-123", "CBLite list id should match");
    Require(list_result.documents.front().title == "Test Page", "CBLite list title should match");
    Require(
        list_result.documents.front().parent_id == std::make_optional<std::string>("parent-page"),
        "CBLite list parent id should match");
    Require(list_result.documents.front().workspace_id == "engineering",
            "CBLite list workspace id should match");
    Require(list_result.documents.front().sort_order == 42, "CBLite list sort order should match");
    Require(list_result.documents.front().created_by == "creator",
            "CBLite list created_by should match");
    Require(list_result.documents.front().updated_by == "editor",
            "CBLite list updated_by should match");
    Require(list_result.documents.front().content_version == 5,
            "CBLite list content_version should match");

    cppwiki::storage::DocumentConflictRecord conflict{
        .id = "conflict-1",
        .document_id = "page-123",
        .workspace_id = "engineering",
        .base_version = 5,
        .local_snapshot = R"({"title":"Local"})",
        .remote_snapshot = R"({"title":"Remote"})",
        .local_updated_by = "creator",
        .remote_updated_by = "reviewer",
        .detected_at = "2026-06-30T11:00:00.000Z",
        .resolution_state = "pending",
    };

    const auto save_conflict = repository.SaveConflict(conflict);
    Require(!save_conflict.error, "CBLite conflict save should succeed");

    const auto load_conflict = repository.LoadConflict("conflict-1");
    Require(load_conflict.conflict.has_value(), "CBLite conflict should load");
    Require(load_conflict.conflict->document_id == "page-123",
            "Loaded CBLite conflict document id should match");
    Require(load_conflict.conflict->remote_updated_by == "reviewer",
            "Loaded CBLite conflict remote_updated_by should match");

    const auto list_conflicts = repository.ListConflicts();
    Require(!list_conflicts.error, "CBLite conflict list should succeed");
    Require(list_conflicts.conflicts.size() == 1, "CBLite should list saved conflict");

    const auto sync_status = repository.GetSyncStatus();
    Require(sync_status.has_conflicts, "CBLite sync status should expose pending conflicts");
    Require(sync_status.conflict_count == 1,
            "CBLite sync status should expose pending conflict count");

    const auto resolve_conflict = repository.ResolveConflict("conflict-1");
    Require(!resolve_conflict.error, "CBLite should resolve conflict");
    Require(repository.LoadConflict("conflict-1").conflict->resolution_state == "resolved",
            "CBLite should persist resolved state");

    const auto dismissed_conflict = repository.DismissConflict("conflict-1");
    Require(!dismissed_conflict.error, "CBLite should dismiss conflict");
    Require(repository.LoadConflict("conflict-1").conflict->resolution_state == "dismissed",
            "CBLite should persist dismissed state");

    const auto sync_status_after_resolution = repository.GetSyncStatus();
    Require(!sync_status_after_resolution.has_conflicts,
            "CBLite sync status should ignore non-pending conflicts");
    Require(sync_status_after_resolution.conflict_count == 0,
            "CBLite sync status should count only pending conflicts");

    const auto delete_result = repository.DeleteDocument("page-123");
    Require(!delete_result.error, "CBLite delete should succeed");
    const auto deleted_load = repository.LoadDocument("page-123");
    Require(!deleted_load.document.has_value(), "Deleted CBLite document should not load");
    Require(!repository.LoadConflict("conflict-1").conflict.has_value(),
            "Deleting CBLite document should remove related conflict");
  }

  spdlog::info("CBLite save/load cycle passed successfully");
  std::filesystem::remove_all(test_directory.parent_path().parent_path());
}

auto TestCbliteRepositoryAttachmentLifecycle() -> void {
  const auto test_directory =
      std::filesystem::temp_directory_path() / "cppwiki-cblite-attachment-test";
  std::filesystem::remove_all(test_directory);

  cppwiki::storage::CbliteDocumentRepository repository({
      .database_directory = test_directory,
      .database_name = "attachment_test",
  });
  const cppwiki::storage::AttachmentData attachment{
      .metadata =
          cppwiki::storage::AttachmentMetadata{
              .id = "a1dcb4e6-8442-4ee4-94b4-8cef8d5c1f16",
              .workspace_id = "engineering",
              .filename = "architecture.png",
              .mime_type = "image/png",
              .size_bytes = 4,
              .sha256 = "0123456789abcdef",
              .created_at = "2026-08-31T10:00:00Z",
              .created_by = "tester",
          },
      .bytes = {0x89, 0x50, 0x4E, 0x47},
  };

  Require(!repository.SaveAttachment(attachment).error, "CBLite must save attachment");
  const auto loaded =
      repository.LoadAttachment(attachment.metadata.id, attachment.metadata.workspace_id);
  Require(!loaded.error && loaded.attachment.has_value(), "CBLite attachment must load");
  Require(loaded.attachment->metadata.filename == attachment.metadata.filename,
          "CBLite attachment metadata must round-trip");
  Require(loaded.attachment->bytes == attachment.bytes,
          "CBLite attachment Blob bytes must round-trip");

  const auto wrong_workspace =
      repository.LoadAttachment(attachment.metadata.id, "another-workspace");
  Require(!wrong_workspace.attachment.has_value() && wrong_workspace.error.has_value(),
          "CBLite must reject attachment from another workspace");

  const auto listed = repository.ListAttachments(attachment.metadata.workspace_id);
  Require(!listed.error && listed.attachments.size() == 1,
          "CBLite must list workspace attachments");
  Require(listed.attachments.front().id == attachment.metadata.id,
          "CBLite listed attachment ID must match");

  std::filesystem::remove_all(test_directory);
}

// A Mermaid block is a custom BlockNote block with multi-line inline content.  Keep this
// round-trip separate from the generic paragraph test above: a successful SaveDocument log is
// not enough if the stored snapshot cannot later be handed back to the editor unchanged.
auto TestCbliteRepositoryPreservesMermaidSnapshot() -> void {
  const auto test_directory =
      std::filesystem::temp_directory_path() / "cppwiki-cblite-mermaid-test" / "database";
  std::filesystem::remove_all(test_directory);

  cppwiki::storage::CbliteDocumentRepository repository({
      .database_directory = test_directory,
      .database_name = "test_wiki_db",
  });

  constexpr auto kSnapshot =
      R"({"id":"mermaid-page","schema_version":1,"title":"Diagram","blocks":[{"id":"mermaid-block","type":"mermaid","props":{},"content":[{"type":"text","text":"graph TD\n  A[Start] --> B{Decision}\n  B -->|Yes| C[Done]","styles":{}}],"children":[]}]})";
  cppwiki::storage::DocumentRecord document{
      .metadata =
          {
              .id = "mermaid-page",
              .schema_version = cppwiki::document::SchemaVersion::kV1,
              .title = "Diagram",
              .workspace_id = "default",
              .created_at = "2026-07-20T00:00:00.000Z",
              .updated_at = "2026-07-20T00:00:00.000Z",
              .created_by = "test",
              .updated_by = "test",
              .content_version = 1,
          },
      .raw_snapshot_json = kSnapshot,
  };

  Require(!repository.SaveDocument(document).error, "Mermaid snapshot should save");
  const auto loaded = repository.LoadDocument("mermaid-page");
  Require(loaded.document.has_value(), "Mermaid snapshot should load");
  Require(loaded.document->raw_snapshot_json == kSnapshot,
          "Mermaid snapshot bytes must survive the CBLite round-trip");
  Require(loaded.document->snapshot.blocks.has_value() &&
              loaded.document->snapshot.blocks->size() == 1 &&
              loaded.document->snapshot.blocks->front().type == "mermaid",
          "Mermaid block must remain available after loading");

  std::filesystem::remove_all(test_directory.parent_path());
}

auto MakeDocument(std::string id, std::string title, std::int32_t sort_order)
    -> cppwiki::storage::DocumentRecord {
  return cppwiki::storage::DocumentRecord{
      .metadata =
          {
              .id = std::move(id),
              .schema_version = cppwiki::document::SchemaVersion::kV1,
              .title = std::move(title),
              .workspace_id = "engineering",
              .parent_id = std::nullopt,
              .sort_order = sort_order,
              .created_at = "2026-07-01T07:00:00.000Z",
              .updated_at = "2026-07-01T07:00:00.000Z",
              .created_by = "tester",
              .updated_by = "tester",
              .content_version = 1,
          },
      .snapshot =
          {
              .id = std::string("snapshot"),
              .schema_version = 1,
              .title = std::string("snapshot"),
              .blocks = {},
          },
      .raw_snapshot_json = R"({"id":"snapshot","schema_version":1,"title":"snapshot","blocks":[]})",
  };
}

auto TestCbliteRepositoryRefreshesStaleIndexAfterExternalWrite() -> void {
  const auto test_directory =
      std::filesystem::temp_directory_path() / "cppwiki-cblite-stale-index" / "nested" / "database";
  std::filesystem::remove_all(test_directory);

  cppwiki::storage::CbliteDocumentRepositoryOptions options{
      .database_directory = test_directory,
      .database_name = "test_wiki_db",
  };

  cppwiki::storage::CbliteDocumentRepository primary(options);
  cppwiki::storage::CbliteDocumentRepository secondary(options);

  Require(!primary.SaveDocument(MakeDocument("page-1", "First", 1)).error,
          "primary seed document should save");

  const auto initial_list = primary.ListDocuments();
  Require(!initial_list.error, "primary initial list should succeed");
  Require(initial_list.documents.size() == 1, "primary initial list should have one document");

  Require(!secondary.SaveDocument(MakeDocument("page-2", "Second", 2)).error,
          "secondary external write should save");

  bool observed_external_document = false;
  for (int attempt = 0; attempt < 20; ++attempt) {
    const auto list_result = primary.ListDocuments();
    Require(!list_result.error, "primary list after external write should succeed");
    if (list_result.documents.size() == 2) {
      observed_external_document = true;
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }

  Require(observed_external_document,
          "primary repository should rebuild stale index after external collection change");

  std::filesystem::remove_all(test_directory.parent_path().parent_path());
}

auto TestCbliteRepositoryPromotesLocalDocumentsAfterSyncBootstrap() -> void {
  const auto test_directory = std::filesystem::temp_directory_path() /
                              "cppwiki-cblite-promote-local" / "nested" / "database";
  std::filesystem::remove_all(test_directory);

  cppwiki::storage::CbliteDocumentRepository repository(
      cppwiki::storage::CbliteDocumentRepositoryOptions{
          .database_directory = test_directory,
          .database_name = "test_wiki_db",
      });

  Require(!repository.SaveDocument(MakeDocument("page-promote", "Offline Draft", 1)).error,
          "local document should save before sync bootstrap");

  cppwiki::sync::SyncBootstrap bootstrap;
  bootstrap.available = true;
  bootstrap.enabled = true;
  bootstrap.gateway_url = QStringLiteral("http://127.0.0.1:4984/cppwiki");
  bootstrap.database_name = QStringLiteral("cppwiki");
  bootstrap.auth_mode = QStringLiteral("oidc_access_token_passthrough");
  bootstrap.token_passthrough = true;
  bootstrap.channels = {QStringLiteral("workspace:engineering")};

  const auto apply_result = repository.ApplySyncBootstrap(bootstrap);
  if (apply_result.error) {
    spdlog::error("ApplySyncBootstrap failed: {}", apply_result.error->message);
  }
  Require(!apply_result.error,
          "sync bootstrap should promote local workspace documents without collection mismatch");

  const auto loaded = repository.LoadDocument("page-promote");
  Require(loaded.document.has_value(), "promoted document should still load");
  Require(loaded.document->metadata.workspace_id == "engineering",
          "promoted document should preserve workspace id");

  std::filesystem::remove_all(test_directory.parent_path().parent_path());
}

// Sync bootstrap can arrive before a fresh repository has saved or loaded its first document.
// Applying it must open the database before it inspects the local/synced collections.
auto TestCbliteRepositoryAppliesSyncBootstrapToFreshDatabase() -> void {
  const auto test_directory =
      std::filesystem::temp_directory_path() / "cppwiki-cblite-fresh-sync-bootstrap";
  std::filesystem::remove_all(test_directory);

  cppwiki::storage::CbliteDocumentRepository repository({
      .database_directory = test_directory,
      .database_name = "fresh_sync_bootstrap",
  });

  cppwiki::sync::SyncBootstrap bootstrap;
  bootstrap.available = true;
  bootstrap.enabled = true;
  bootstrap.gateway_url = QStringLiteral("http://127.0.0.1:4984/cppwiki");
  bootstrap.database_name = QStringLiteral("cppwiki");
  bootstrap.auth_mode = QStringLiteral("oidc_access_token_passthrough");
  bootstrap.token_passthrough = true;
  bootstrap.channels = {QStringLiteral("workspace:engineering")};

  Require(!repository.ApplySyncBootstrap(bootstrap).error,
          "sync bootstrap should configure a fresh CBLite repository");
  std::filesystem::remove_all(test_directory);
}

// A workspace can lose its current sync-channel mapping while an existing document remains in
// the synced collection. Updates must follow that existing document, otherwise a soft-delete is
// written to local_documents while LoadDocument() continues to return the stale synced copy.
auto TestCbliteRepositoryUpdatesExistingSyncedDocumentAfterChannelChange() -> void {
  const auto test_directory = std::filesystem::temp_directory_path() /
                              "cppwiki-cblite-existing-sync-document" / "nested" / "database";
  std::filesystem::remove_all(test_directory);

  cppwiki::storage::CbliteDocumentRepository repository({
      .database_directory = test_directory,
      .database_name = "test_wiki_db",
  });
  Require(!repository.SaveDocument(MakeDocument("page-channel-change", "Original", 1)).error,
          "local document should save before sync bootstrap");

  cppwiki::sync::SyncBootstrap synced_bootstrap;
  synced_bootstrap.available = true;
  synced_bootstrap.enabled = true;
  synced_bootstrap.gateway_url = QStringLiteral("http://127.0.0.1:4984/cppwiki");
  synced_bootstrap.database_name = QStringLiteral("cppwiki");
  synced_bootstrap.auth_mode = QStringLiteral("oidc_access_token_passthrough");
  synced_bootstrap.token_passthrough = true;
  synced_bootstrap.channels = {QStringLiteral("workspace:engineering")};
  Require(!repository.ApplySyncBootstrap(synced_bootstrap).error,
          "sync bootstrap should promote the document");

  auto changed_bootstrap = synced_bootstrap;
  changed_bootstrap.channels = {QStringLiteral("workspace:other-workspace")};
  Require(!repository.ApplySyncBootstrap(changed_bootstrap).error,
          "changed sync bootstrap should apply");

  auto document = repository.LoadDocument("page-channel-change");
  Require(document.document.has_value(), "promoted document should load before soft-delete");
  document.document->metadata.trashed_at = "2026-08-25T12:00:00.000Z";
  Require(!repository.SaveDocument(*document.document).error,
          "soft-delete update should save to the owning collection");

  const auto reloaded = repository.LoadDocument("page-channel-change");
  Require(reloaded.document.has_value(), "soft-deleted document should still load");
  Require(reloaded.document->metadata.trashed_at.has_value(),
          "reloaded document must retain its trashed state");

  const auto listed = repository.ListDocuments();
  Require(!listed.error, "listing soft-deleted document should succeed");
  Require(listed.documents.size() == 1, "soft-delete must not create a duplicate document");
  Require(listed.documents.front().trashed_at.has_value(),
          "list must return the updated trashed state");

  std::filesystem::remove_all(test_directory.parent_path().parent_path());
}

auto MakePendingConflict(std::string id, std::string document_id, std::string detected_at,
                         std::string local_updated_by, std::string remote_updated_by)
    -> cppwiki::storage::DocumentConflictRecord {
  return cppwiki::storage::DocumentConflictRecord{
      .id = std::move(id),
      .document_id = std::move(document_id),
      .workspace_id = "engineering",
      .base_version = 2,
      .local_snapshot = R"({"title":"Local version"})",
      .remote_snapshot = R"({"title":"Remote version"})",
      .local_updated_by = std::move(local_updated_by),
      .remote_updated_by = std::move(remote_updated_by),
      .detected_at = std::move(detected_at),
      .resolution_state = "pending",
  };
}

auto TestCbliteRepositoryConflictLifecycleFromExternalPendingRecord() -> void {
  const auto test_directory = std::filesystem::temp_directory_path() /
                              "cppwiki-cblite-conflict-lifecycle" / "nested" / "database";
  std::filesystem::remove_all(test_directory);

  cppwiki::storage::CbliteDocumentRepositoryOptions options{
      .database_directory = test_directory,
      .database_name = "test_wiki_db",
  };

  cppwiki::storage::CbliteDocumentRepository primary(options);
  cppwiki::storage::CbliteDocumentRepository secondary(options);

  Require(!primary.SaveDocument(MakeDocument("page-conflict", "Base", 1)).error,
          "primary should seed base document for conflict lifecycle test");

  const auto first_pending = MakePendingConflict("conflict-e2e-1", "page-conflict",
                                                 "2026-07-01T11:00:00.000Z", "alice", "bob");
  Require(!secondary.SaveConflict(first_pending).error,
          "secondary should persist externally detected pending conflict");

  const auto saw_pending_conflict = WaitUntil([&primary]() {
    const auto list = primary.ListConflicts();
    return !list.error && list.conflicts.size() == 1 &&
           list.conflicts.front().resolution_state == "pending";
  });
  Require(saw_pending_conflict,
          "primary should observe externally persisted pending conflict through repository index "
          "refresh");

  const auto pending_status = primary.GetSyncStatus();
  Require(pending_status.has_conflicts,
          "primary sync status should report pending conflict after external ingestion");
  Require(pending_status.conflict_count == 1,
          "primary sync status should report exactly one pending conflict");

  const auto resolve_result = primary.ResolveConflict("conflict-e2e-1");
  Require(!resolve_result.error, "primary should resolve externally ingested pending conflict");

  const auto resolved_state_replicated = WaitUntil([&secondary]() {
    const auto loaded = secondary.LoadConflict("conflict-e2e-1");
    return loaded.conflict.has_value() && loaded.conflict->resolution_state == "resolved";
  });
  Require(
      resolved_state_replicated,
      "resolved state should be visible across repository instances sharing the same CBLite db");

  const auto status_after_resolve = primary.GetSyncStatus();
  Require(!status_after_resolve.has_conflicts,
          "resolved conflict should no longer contribute to pending conflict status");
  Require(status_after_resolve.conflict_count == 0,
          "resolved conflict should decrement pending conflict count to zero");

  const auto second_pending = MakePendingConflict("conflict-e2e-2", "page-conflict",
                                                  "2026-07-01T11:05:00.000Z", "carol", "dave");
  Require(!secondary.SaveConflict(second_pending).error,
          "secondary should persist a second pending conflict for dismiss path");

  const auto saw_second_pending = WaitUntil([&primary]() {
    const auto list = primary.ListConflicts();
    if (list.error) {
      return false;
    }
    return std::ranges::any_of(list.conflicts, [](const auto& conflict) {
      return conflict.id == "conflict-e2e-2" && conflict.resolution_state == "pending";
    });
  });
  Require(saw_second_pending, "primary should observe second pending conflict before dismiss flow");

  const auto dismiss_result = primary.DismissConflict("conflict-e2e-2");
  Require(!dismiss_result.error, "primary should dismiss externally ingested pending conflict");

  const auto dismissed_state_replicated = WaitUntil([&secondary]() {
    const auto loaded = secondary.LoadConflict("conflict-e2e-2");
    return loaded.conflict.has_value() && loaded.conflict->resolution_state == "dismissed";
  });
  Require(
      dismissed_state_replicated,
      "dismissed state should be visible across repository instances sharing the same CBLite db");

  const auto status_after_dismiss = primary.GetSyncStatus();
  Require(!status_after_dismiss.has_conflicts,
          "dismissed conflict should not contribute to pending conflict status");
  Require(status_after_dismiss.conflict_count == 0,
          "dismissed conflict should keep pending conflict count at zero");

  std::filesystem::remove_all(test_directory.parent_path().parent_path());
}

auto TestCbliteRepositoryOfflineEditReconnectPushPull() -> void {
  const auto test_directory =
      std::filesystem::temp_directory_path() / "cppwiki-cblite-offline-e2e" / "nested" / "database";
  std::filesystem::remove_all(test_directory);

  cppwiki::storage::CbliteDocumentRepositoryOptions options{
      .database_directory = test_directory,
      .database_name = "test_wiki_db",
  };

  cppwiki::storage::CbliteDocumentRepository client_a(options);
  cppwiki::storage::CbliteDocumentRepository client_b(options);

  // 1. Client A and B are online and see the seeded document
  Require(!client_a.SaveDocument(MakeDocument("page-e2e-1", "Initial Content", 1)).error,
          "Client A seeds initial document");

  const auto list_b = client_b.ListDocuments();
  Require(list_b.documents.size() == 1, "Client B receives the initial document");

  // 2. Client A goes offline (offline edit)
  auto doc_a = client_a.LoadDocument("page-e2e-1");
  Require(doc_a.document.has_value(), "Client A loads document");
  doc_a.document->metadata.title = "Offline Edited Title";
  doc_a.document->metadata.updated_at = "2026-07-01T13:00:00.000Z";
  doc_a.document->metadata.updated_by = "client-a";

  Require(!client_a.SaveDocument(*doc_a.document).error, "Client A saves offline edit");

  // 3. Client B reconnects and pulls changes
  bool b_received_changes = false;
  for (int attempt = 0; attempt < 20; ++attempt) {
    auto doc_b = client_b.LoadDocument("page-e2e-1");
    if (doc_b.document.has_value() && doc_b.document->metadata.title == "Offline Edited Title") {
      b_received_changes = true;
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }

  Require(b_received_changes, "Client B successfully receives Client A's offline edits");

  std::filesystem::remove_all(test_directory.parent_path().parent_path());
}

}  // namespace
auto TestCbliteRepositoryKnowledgeRecordLifecycle() -> void;
auto TestCbliteRepositoryArtifactRecordLifecycle() -> void;
auto TestCbliteContextPackRecordLifecycle() -> void;
auto TestCbliteRepositoryMeetingRecorderRoundTrip() -> void;
auto TestCbliteRepositorySearchAccess() -> void;

auto TestCbliteRepositorySearchAccess() -> void {
  const auto test_directory =
      std::filesystem::temp_directory_path() / "cppwiki-cblite-search-test" / "database";
  std::filesystem::remove_all(test_directory);
  const cppwiki::storage::CbliteDocumentRepositoryOptions options{
      .database_directory = test_directory,
      .database_name = "search_test_db",
  };
  auto repository = std::make_shared<cppwiki::storage::CbliteDocumentRepository>(options);
  auto record = MakeDocument("page-search", "Search page", 0);
  const QJsonObject block{
      {QStringLiteral("id"), QStringLiteral("b1")},
      {QStringLiteral("type"), QStringLiteral("paragraph")},
      {QStringLiteral("content"),
       QJsonArray{QJsonObject{
           {QStringLiteral("type"), QStringLiteral("text")},
           {QStringLiteral("text"), QStringLiteral("cblite unique phrase")},
           {QStringLiteral("styles"), QJsonObject{}},
       }}},
  };
  record.raw_snapshot_json =
      cppwiki::document::MakeBlockNoteSnapshotJson("page-search", "Search page", QJsonArray{block})
          .toStdString();
  Require(!repository->SaveDocument(record).error.has_value(),
          "the CBLite search fixture should save");

  cppwiki::storage::RepositoryDocumentAccess access(repository);
  cppwiki::plugins::InlineExecutor executor;
  cppwiki::plugins::PlatformServices services;
  services.documents = &access;
  cppwiki::plugins::PluginHost host(executor, services);
  Require(cppwiki::plugins::RegisterWikiFtsPlugin(host).empty(),
          "the FTS plugin should register on CBLite storage");
  host.LoadAll();
  host.StartAll();
  Require(host.State("cppwiki.search.fts") == cppwiki::plugins::PluginState::kStarted,
          "the FTS plugin should start on CBLite storage");
  const auto results = host.Search("cblite unique phrase");
  bool found = false;
  for (const auto& result : results) {
    if (result.provider_id == "cppwiki.search.fts" &&
        result.response.status == cppwiki::plugins::SearchStatus::kOk) {
      for (const auto& hit : result.response.hits) {
        if (hit.document_id == "page-search" && hit.kind == "wikiPage") {
          found = true;
        }
      }
    }
  }
  Require(found, "CBLite documents should be searchable through DocumentAccess");
  host.StopAll();
  std::filesystem::remove_all(test_directory);
}

auto TestCbliteRepositoryMeetingRecorderRoundTrip() -> void {
  const auto test_directory =
      std::filesystem::temp_directory_path() / "cppwiki-cblite-meeting-test" / "database";
  std::filesystem::remove_all(test_directory);
  cppwiki::storage::CbliteDocumentRepositoryOptions options{
      .database_directory = test_directory,
      .database_name = "test_meeting_db",
  };
  std::string document_id;
  {
    auto repository = std::make_shared<cppwiki::storage::CbliteDocumentRepository>(options);
    int tick = 0;
    cppwiki::meeting::MeetingRecorder recorder(repository, "tester", [&tick]() {
      return "2026-12-18T10:00:0" + std::to_string(tick++) + ".000Z";
    });
    std::string error;
    Require(
        recorder.BeginCall(
            {.call_id = "call-cblite", .workspace_id = "engineering", .title = "CBLite meeting"},
            &error),
        "the CBLite meeting should be created");
    Require(recorder.AppendPhrase("call-cblite",
                                  cppwiki::document::MeetingTranscriptPhrase{
                                      .evidence_id = "e-cblite",
                                      .track_id = "host#1",
                                      .role = cppwiki::document::MeetingTrackRole::kHost,
                                      .speaker_name = "Dana",
                                      .start_ms = 100,
                                      .end_ms = 900,
                                      .text = "hello from cblite",
                                  },
                                  &error),
            "the CBLite meeting phrase should be persisted");
    Require(recorder.SetState("call-cblite", cppwiki::document::MeetingLifecycleState::kCompleted,
                              {}, &error),
            "the CBLite meeting should complete");
    Require(recorder.SetSummary(
                "call-cblite",
                QJsonObject{
                    {QStringLiteral("format"), 2},
                    {QStringLiteral("overview"),
                     QJsonObject{
                         {QStringLiteral("text"), QStringLiteral("Discussed CBLite")},
                         {QStringLiteral("evidence_ids"), QJsonArray{QStringLiteral("e-cblite")}},
                     }},
                    {QStringLiteral("key_points"), QJsonArray{}},
                    {QStringLiteral("tasks"), QJsonArray{}},
                    {QStringLiteral("open_questions"), QJsonArray{}},
                },
                &error),
            "the CBLite meeting summary should persist");
    const auto id = recorder.DocumentIdForCall("call-cblite");
    Require(id.has_value(), "the recorder should map the call");
    document_id = *id;
  }
  {
    auto repository = std::make_shared<cppwiki::storage::CbliteDocumentRepository>(options);
    const auto loaded = repository->LoadDocument(document_id);
    Require(loaded.document.has_value(), "the CBLite meeting should survive a reopen");
    Require(loaded.document->metadata.kind == cppwiki::document::DocumentKind::kMeeting,
            "the CBLite meeting should keep its kind");
    cppwiki::document::MeetingDocument parsed;
    Require(cppwiki::document::ParseMeetingDocument(loaded.document->raw_snapshot_json, &parsed,
                                                    nullptr),
            "the CBLite meeting snapshot should parse");
    Require(parsed.state == cppwiki::document::MeetingLifecycleState::kCompleted,
            "the CBLite meeting should keep its completed state");
    Require(parsed.phrases.size() == 1 && parsed.phrases[0].evidence_id == "e-cblite",
            "the CBLite transcript should keep its phrase and evidence id");
    Require(parsed.summary.has_value() && parsed.summary->value(QStringLiteral("overview"))
                                                  .toObject()
                                                  .value(QStringLiteral("text"))
                                                  .toString() == "Discussed CBLite",
            "the CBLite meeting should keep its stored summary");
    const auto values = repository->ListPagePropertyValues("engineering", document_id);
    Require(!values.error && !values.values.empty(),
            "the CBLite meeting typed properties should survive a reopen");
  }
  std::filesystem::remove_all(test_directory);
}

auto main() -> int {
  TestCbliteRepositoryAttachmentLifecycle();
  try {
    TestCbliteRepositorySaveLoad();
    TestCbliteRepositoryPreservesMermaidSnapshot();
    TestCbliteRepositoryRefreshesStaleIndexAfterExternalWrite();
    TestCbliteRepositoryPromotesLocalDocumentsAfterSyncBootstrap();
    TestCbliteRepositoryAppliesSyncBootstrapToFreshDatabase();
    TestCbliteRepositoryUpdatesExistingSyncedDocumentAfterChannelChange();
    TestCbliteRepositoryConflictLifecycleFromExternalPendingRecord();
    TestCbliteRepositoryOfflineEditReconnectPushPull();
    TestCbliteRepositoryKnowledgeRecordLifecycle();
    TestCbliteRepositoryArtifactRecordLifecycle();
    TestCbliteContextPackRecordLifecycle();
    TestCbliteRepositoryMeetingRecorderRoundTrip();
    TestCbliteRepositorySearchAccess();
  } catch (const std::exception& e) {
    spdlog::error("Unhandled exception: {}", e.what());
    return EXIT_FAILURE;
  }

  spdlog::info("cppwiki_cblite_repository_tests passed");
  return EXIT_SUCCESS;
}

auto TestCbliteRepositoryKnowledgeRecordLifecycle() -> void {
  const auto test_directory =
      std::filesystem::temp_directory_path() / "cppwiki-cblite-knowledge-record-test";
  std::filesystem::remove_all(test_directory);
  const cppwiki::storage::CbliteDocumentRepositoryOptions options{
      .database_directory = test_directory,
      .database_name = "knowledge_records",
  };
  const cppwiki::knowledge::AuditMetadata audit{
      .created_at = "2026-09-08T10:00:00Z",
      .updated_at = "2026-09-08T10:00:00Z",
      .created_by = "tester",
      .updated_by = "tester",
  };
  const cppwiki::knowledge::PropertyDefinition property{
      .id = "property-status",
      .workspace_id = "engineering",
      .name = "Status",
      .value_kind = cppwiki::knowledge::PropertyValueKind::kSelect,
      .options = {"Draft", "Approved"},
      .audit = audit,
  };
  const cppwiki::knowledge::RelationType relation_type{
      .id = "relation-depends-on",
      .workspace_id = "engineering",
      .name = "Depends on",
      .inverse_name = "Required by",
      .audit = audit,
  };
  {
    cppwiki::storage::CbliteDocumentRepository repository(options);
    Require(!repository.SavePropertyDefinition(property).error,
            "CBLite should save a property definition");
    Require(!repository
                 .SavePagePropertyValue({
                     .id = "value-auth-status",
                     .workspace_id = "engineering",
                     .page_id = "page-auth",
                     .property_definition_id = "property-status",
                     .values = {"Draft"},
                     .audit = audit,
                 })
                 .error,
            "CBLite should save a page property value");
    Require(!repository.SaveRelationType(relation_type).error,
            "CBLite should save a relation type");
    Require(!repository
                 .SavePageRelation({
                     .id = "relation-auth-api",
                     .workspace_id = "engineering",
                     .relation_type_id = "relation-depends-on",
                     .source_page_id = "page-auth",
                     .target_page_id = "page-api",
                     .audit = audit,
                 })
                 .error,
            "CBLite should save a page relation");
  }
  {
    cppwiki::storage::CbliteDocumentRepository repository(options);
    Require(repository.ListPropertyDefinitions("engineering").definitions.size() == 1,
            "CBLite should persist property definitions");
    Require(repository.ListPagePropertyValues("engineering", "page-auth").values.size() == 1,
            "CBLite should persist page property values");
    Require(repository.ListRelationTypes("engineering").relation_types.size() == 1,
            "CBLite should persist relation types");
    Require(repository.ListPageRelations("engineering", "page-auth").relations.size() == 1,
            "CBLite should persist page relations");
    Require(!repository.DeleteKnowledgeForPage("engineering", "page-auth").error,
            "CBLite page knowledge cleanup should succeed");
    Require(repository.ListPagePropertyValues("engineering", "page-auth").values.empty(),
            "CBLite page cleanup should remove property values");
    Require(repository.ListPageRelations("engineering", "page-auth").relations.empty(),
            "CBLite page cleanup should remove page relations");
  }
  std::filesystem::remove_all(test_directory);
}

// Engineering Context Artifact Model Contract (#201, issue #230): RepositoryArtifact/AgentRun/
// ResultReference follow the same reopen-and-persist and delete contract exercised above for the
// pre-existing knowledge record types.
auto TestCbliteRepositoryArtifactRecordLifecycle() -> void {
  const auto test_directory =
      std::filesystem::temp_directory_path() / "cppwiki-cblite-artifact-record-test";
  std::filesystem::remove_all(test_directory);
  const cppwiki::storage::CbliteDocumentRepositoryOptions options{
      .database_directory = test_directory,
      .database_name = "artifact_records",
  };
  const cppwiki::knowledge::AuditMetadata audit{
      .created_at = "2026-09-17T10:00:00Z",
      .updated_at = "2026-09-17T10:00:00Z",
      .created_by = "tester",
      .updated_by = "tester",
  };
  const cppwiki::knowledge::RepositoryArtifact repository_artifact{
      .id = "repo-cppwiki",
      .workspace_id = "engineering",
      .name = "CppWiki",
      .remote_url = "git@github.com:Artem535/CppWiki.git",
      .default_branch = "main",
      .audit = audit,
  };
  const cppwiki::knowledge::AgentRun agent_run{
      .id = "run-a",
      .workspace_id = "engineering",
      .task_id = "page-task-a",
      .context_pack_ref = "pack-v1",
      .runtime_id = "claude-code",
      .status = cppwiki::knowledge::AgentRunStatus::kRunning,
      .started_at = "2026-09-17T10:00:00Z",
      .audit = audit,
  };
  const cppwiki::knowledge::ResultReference result_reference{
      .id = "result-1",
      .workspace_id = "engineering",
      .agent_run_id = "run-a",
      .kind = cppwiki::knowledge::ResultReferenceKind::kGitRef,
      .locator = "refs/heads/agent/run-a-result",
      .created_at = "2026-09-17T10:00:00Z",
      .created_by = "system",
  };
  {
    cppwiki::storage::CbliteDocumentRepository repository(options);
    Require(!repository.SaveRepositoryArtifact(repository_artifact).error,
            "CBLite should save a repository artifact");
    Require(!repository.SaveAgentRun(agent_run).error, "CBLite should save an agent run");
    Require(!repository.SaveResultReference(result_reference).error,
            "CBLite should save a result reference");
  }
  {
    cppwiki::storage::CbliteDocumentRepository repository(options);
    Require(repository.ListRepositoryArtifacts("engineering").artifacts.size() == 1,
            "CBLite should persist repository artifacts");
    Require(repository.ListAgentRuns("engineering").runs.size() == 1,
            "CBLite should persist agent runs");
    Require(repository.ListResultReferences("engineering", "run-a").references.size() == 1,
            "CBLite should persist result references");

    Require(!repository.DeleteResultReference("result-1").error,
            "deleting a result reference should succeed");
    Require(repository.ListResultReferences("engineering", "run-a").references.empty(),
            "deleted result reference must not be listed");
    Require(!repository.DeleteAgentRun("run-a").error, "deleting an agent run should succeed");
    Require(repository.ListAgentRuns("engineering").runs.empty(),
            "deleted agent run must not be listed");
    Require(!repository.DeleteRepositoryArtifact("repo-cppwiki").error,
            "deleting a repository artifact should succeed");
    Require(repository.ListRepositoryArtifacts("engineering").artifacts.empty(),
            "deleted repository artifact must not be listed");
  }
  std::filesystem::remove_all(test_directory);
}

auto TestCbliteContextPackRecordLifecycle() -> void {
  const auto test_directory =
      std::filesystem::temp_directory_path() / "cppwiki-cblite-context-pack-record-test";
  std::filesystem::remove_all(test_directory);
  const cppwiki::storage::CbliteDocumentRepositoryOptions options{
      .database_directory = test_directory,
      .database_name = "context_pack_records",
  };
  const cppwiki::knowledge::AuditMetadata audit{
      .created_at = "2026-09-18T10:00:00Z",
      .updated_at = "2026-09-18T10:00:00Z",
      .created_by = "tester",
      .updated_by = "tester",
  };
  const cppwiki::knowledge::ContextPack context_pack{
      .id = "pack-a",
      .workspace_id = "engineering",
      .task_id = "page-task-a",
      .task_intent = "Fix the login bug",
      .items =
          {
              cppwiki::knowledge::ContextPackItem{
                  .id = "item-1",
                  .relation_id = "edge-1",
                  .artifact_kind = cppwiki::knowledge::ArtifactKind::kPage,
                  .artifact_id = "page-auth",
                  .included = true,
              },
          },
      .repository_guidance = "Follow the existing auth module conventions.",
      .state = cppwiki::knowledge::ContextPackState::kDraft,
      .audit = audit,
  };
  {
    cppwiki::storage::CbliteDocumentRepository repository(options);
    Require(!repository.SaveContextPack(context_pack).error, "CBLite should save a context pack");
  }
  {
    cppwiki::storage::CbliteDocumentRepository repository(options);
    const auto packs = repository.ListContextPacks("engineering", "page-task-a");
    Require(packs.packs.size() == 1, "CBLite should persist context packs");
    Require(packs.packs.front().task_intent == "Fix the login bug",
            "context pack fields should round-trip");
    Require(packs.packs.front().items.size() == 1 &&
                packs.packs.front().items.front().artifact_id == "page-auth",
            "context pack items should round-trip");

    Require(!repository.DeleteContextPack("pack-a").error,
            "deleting a context pack should succeed");
    Require(repository.ListContextPacks("engineering", "page-task-a").packs.empty(),
            "deleted context pack must not be listed");
  }
  std::filesystem::remove_all(test_directory);
}
