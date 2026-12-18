#include "storage/file_document_repository.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "storage/attachment.h"

namespace {

auto Require(bool condition, std::string_view message) -> void {
  if (!condition) {
    spdlog::error("FAIL: {}", message);
    std::exit(EXIT_FAILURE);
  }
}

auto MakeDocument() -> cppwiki::storage::DocumentRecord {
  return cppwiki::storage::DocumentRecord{
      .metadata =
          cppwiki::document::PageMetadata{
              .id = "page-1",
              .schema_version = cppwiki::document::SchemaVersion::kV1,
              .title = "File Repo Page",
              .workspace_id = "engineering",
              .parent_id = std::make_optional<std::string>("workspace-root"),
              .sort_order = 3,
              .created_at = "2026-06-30T10:00:00.000Z",
              .updated_at = "2026-06-30T10:05:00.000Z",
              .created_by = "creator",
              .updated_by = "editor",
              .content_version = 4,
          },
      .snapshot =
          cppwiki::document::BlockNoteDocumentSnapshot{
              .id = std::string("page-1"),
              .schema_version = 1,
              .title = std::string("File Repo Page"),
              .blocks = std::vector<cppwiki::document::BlockNoteBlockSnapshot>{},
          },
      .raw_snapshot_json =
          R"({"id":"page-1","schema_version":1,"title":"File Repo Page","blocks":[]})",
  };
}

auto MakeConflict() -> cppwiki::storage::DocumentConflictRecord {
  return cppwiki::storage::DocumentConflictRecord{
      .id = "conflict-1",
      .document_id = "page-1",
      .workspace_id = "engineering",
      .base_version = 4,
      .local_snapshot = R"({"title":"Local"})",
      .remote_snapshot = R"({"title":"Remote"})",
      .local_updated_by = "alice",
      .remote_updated_by = "bob",
      .detected_at = "2026-06-30T10:06:00.000Z",
      .resolution_state = "pending",
  };
}

auto TestFileRepositoryPersistsDocumentsAndConflicts() -> void {
  const auto storage_directory = std::filesystem::temp_directory_path() / "cppwiki-file-repo-test";
  std::filesystem::remove_all(storage_directory);

  cppwiki::storage::FileDocumentRepository repository(
      cppwiki::storage::FileDocumentRepositoryOptions{.storage_directory = storage_directory});

  const auto document = MakeDocument();
  const auto save_document = repository.SaveDocument(document);
  Require(!save_document.error, "file repository document save should succeed");

  const auto load_document = repository.LoadDocument("page-1");
  Require(load_document.document.has_value(), "file repository should load saved document");
  Require(load_document.document->metadata.updated_by == "editor",
          "file repository should preserve updated_by");
  Require(load_document.document->metadata.content_version == 4,
          "file repository should preserve content_version");

  const auto save_conflict = repository.SaveConflict(MakeConflict());
  Require(!save_conflict.error, "file repository conflict save should succeed");

  const auto load_conflict = repository.LoadConflict("conflict-1");
  Require(load_conflict.conflict.has_value(), "file repository should load saved conflict");
  Require(load_conflict.conflict->remote_updated_by == "bob",
          "file repository should preserve remote_updated_by");

  const auto list_conflicts = repository.ListConflicts();
  Require(!list_conflicts.error, "file repository conflict list should succeed");
  Require(list_conflicts.conflicts.size() == 1, "file repository should list saved conflict");

  const auto resolve_conflict = repository.ResolveConflict("conflict-1");
  Require(!resolve_conflict.error, "file repository should resolve conflict");
  Require(repository.LoadConflict("conflict-1").conflict->resolution_state == "resolved",
          "file repository should persist resolved state");

  const auto dismiss_conflict = repository.DismissConflict("conflict-1");
  Require(!dismiss_conflict.error, "file repository should dismiss conflict");
  Require(repository.LoadConflict("conflict-1").conflict->resolution_state == "dismissed",
          "file repository should persist dismissed state");

  const auto sync_status = repository.GetSyncStatus();
  Require(!sync_status.has_conflicts,
          "file repository sync status should ignore non-pending conflicts");
  Require(sync_status.conflict_count == 0,
          "file repository sync status should count only pending conflicts");

  const auto delete_document = repository.DeleteDocument("page-1");
  Require(!delete_document.error, "file repository document delete should succeed");
  Require(!repository.LoadDocument("page-1").document.has_value(),
          "file repository should delete document");
  Require(!repository.LoadConflict("conflict-1").conflict.has_value(),
          "file repository should delete related conflicts with document");

  std::filesystem::remove_all(storage_directory);
}

// ADR-017: DocumentKind must round-trip through the file repository for every kind, not just
// the (default) wiki page — the on-disk DTO only started carrying this field with this change,
// so this also guards against regressing the kWikiPage-fallback behavior for older records.
auto TestFileRepositoryRoundTripsDocumentKind() -> void {
  const auto storage_directory =
      std::filesystem::temp_directory_path() / "cppwiki-file-repo-kind-test";
  std::filesystem::remove_all(storage_directory);

  cppwiki::storage::FileDocumentRepository repository(
      cppwiki::storage::FileDocumentRepositoryOptions{.storage_directory = storage_directory});

  const auto kinds = std::vector<cppwiki::document::DocumentKind>{
      cppwiki::document::DocumentKind::kWikiPage,
      cppwiki::document::DocumentKind::kJupyterNotebook,
      cppwiki::document::DocumentKind::kExcalidrawCanvas,
  };

  for (const auto kind : kinds) {
    auto document = MakeDocument();
    document.metadata.id = "kind-page-" + cppwiki::document::ToDocumentKindKey(kind);
    document.metadata.kind = kind;

    const auto save_result = repository.SaveDocument(document);
    Require(!save_result.error, "file repository should save a document of any kind");

    const auto load_result = repository.LoadDocument(document.metadata.id);
    Require(load_result.document.has_value(), "file repository should load a document of any kind");
    Require(load_result.document->metadata.kind == kind,
            "file repository should round-trip the saved DocumentKind exactly");
  }

  std::filesystem::remove_all(storage_directory);
}

// Issue #246: a page record as earlier versions wrote it, by hand. `kind_fields` is inserted
// between schema_version and title: empty for a record that predates kinds, otherwise the
// persisted kind field with its trailing comma.
auto WriteLegacyRecord(const std::filesystem::path& pages_directory, const std::string& id,
                       const std::string_view kind_fields) -> void {
  // The snapshot is stored as a JSON string inside the record, so its quotes are escaped.
  auto escaped_snapshot = std::string{};
  for (const char c : std::string_view(R"({"schema_version":1,"title":"Legacy","blocks":[]})")) {
    if (c == '"' || c == '\\') {
      escaped_snapshot += '\\';
    }
    escaped_snapshot += c;
  }

  const auto record = std::string(R"({"id":")") + id + R"(","schema_version":1,)" +
                      std::string(kind_fields) +
                      R"("title":"Legacy","workspace_id":"engineering","parent_id":null,)"
                      R"("sort_order":0,"created_at":"2026-01-01T00:00:00.000Z",)"
                      R"("updated_at":"2026-01-01T00:00:00.000Z","created_by":"creator",)"
                      R"("updated_by":"editor","content_version":1,"raw_snapshot_json":")" +
                      escaped_snapshot + "\"}";
  std::ofstream out(pages_directory / (id + ".json"), std::ios::binary | std::ios::trunc);
  out << record;
}

auto ReadStoredRecord(const std::filesystem::path& pages_directory, const std::string& id)
    -> std::string {
  std::ifstream input(pages_directory / (id + ".json"), std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}

// Issue #246: kinds are resolved through a registry now, but records already on disk must load
// with the kind they were written with, and keep writing the same key afterwards. One record
// predates kinds entirely; the others carry the keys earlier versions persisted, including two
// no build ever knew, which must fall back to the wiki page.
auto TestFileRepositoryLoadsRecordsWrittenBeforeTheKindRegistry() -> void {
  const auto storage_directory =
      std::filesystem::temp_directory_path() / "cppwiki-file-repo-legacy-kind-test";
  std::filesystem::remove_all(storage_directory);
  const auto pages_directory = storage_directory / "pages";
  std::filesystem::create_directories(pages_directory);

  WriteLegacyRecord(pages_directory, "legacy-no-kind", "");
  WriteLegacyRecord(pages_directory, "legacy-notebook", R"("kind":"jupyterNotebook",)");
  WriteLegacyRecord(pages_directory, "legacy-canvas", R"("kind":"excalidrawCanvas",)");
  WriteLegacyRecord(pages_directory, "legacy-board", R"("kind":"projectBoard",)");
  WriteLegacyRecord(pages_directory, "legacy-task", R"("kind":"task",)");
  WriteLegacyRecord(pages_directory, "legacy-retired-kind", R"("kind":"kindNoBuildKnows",)");
  WriteLegacyRecord(pages_directory, "legacy-empty-kind", R"("kind":"",)");

  cppwiki::storage::FileDocumentRepository repository(
      cppwiki::storage::FileDocumentRepositoryOptions{.storage_directory = storage_directory});

  const auto expected = std::vector<std::pair<std::string, cppwiki::document::DocumentKind>>{
      {"legacy-no-kind", cppwiki::document::DocumentKind::kWikiPage},
      {"legacy-notebook", cppwiki::document::DocumentKind::kJupyterNotebook},
      {"legacy-canvas", cppwiki::document::DocumentKind::kExcalidrawCanvas},
      {"legacy-board", cppwiki::document::DocumentKind::kProjectBoard},
      {"legacy-task", cppwiki::document::DocumentKind::kTask},
      {"legacy-retired-kind", cppwiki::document::DocumentKind::kWikiPage},
      {"legacy-empty-kind", cppwiki::document::DocumentKind::kWikiPage},
  };

  for (const auto& [id, kind] : expected) {
    const auto loaded = repository.LoadDocument(id);
    Require(loaded.document.has_value(),
            std::string("a record written by an earlier version should load: ") + id + " -> " +
                (loaded.error ? loaded.error->message : "<no error reported>"));
    Require(loaded.document->metadata.kind == kind,
            "a record should load with the kind it was written with");

    Require(!repository.SaveDocument(*loaded.document).error,
            "a loaded legacy record should save again");
    const auto stored_key = "\"kind\":\"" + cppwiki::document::ToDocumentKindKey(kind) + "\"";
    Require(ReadStoredRecord(pages_directory, id).find(stored_key) != std::string::npos,
            "saving a legacy record should write its kind with the same key as before");
  }

  const auto listed = repository.ListDocuments();
  Require(!listed.error, "legacy records should be listed");
  for (const auto& [id, kind] : expected) {
    const auto found = std::find_if(listed.documents.begin(), listed.documents.end(),
                                    [&](const auto& summary) { return summary.id == id; });
    Require(found != listed.documents.end() && found->kind == kind,
            "a legacy record should be listed with the kind it was written with");
  }

  std::filesystem::remove_all(storage_directory);
}

// Issue #165: trashed_at is a plain metadata field, so it must round-trip through the file
// repository like any other PageMetadata field, and ListDocuments()'s summaries must reflect it
// -- both are what let the bridge layer implement soft-delete/restore purely via
// LoadDocument+SaveDocument, without any repository-level trash-specific storage.
auto TestFileRepositoryRoundTripsTrashedAt() -> void {
  const auto storage_directory =
      std::filesystem::temp_directory_path() / "cppwiki-file-repo-trash-test";
  std::filesystem::remove_all(storage_directory);

  cppwiki::storage::FileDocumentRepository repository(
      cppwiki::storage::FileDocumentRepositoryOptions{.storage_directory = storage_directory});

  auto document = MakeDocument();
  document.metadata.id = "trash-page";
  Require(!repository.SaveDocument(document).error,
          "file repository should save a live (untrashed) document");

  const auto live_list = repository.ListDocuments();
  Require(!live_list.error, "listing a live document should succeed");
  Require(live_list.documents.size() == 1, "the live document should be listed");
  Require(!live_list.documents.front().trashed_at.has_value(),
          "a freshly saved document must not be marked trashed");

  document.metadata.trashed_at = "2026-08-03T12:00:00.000Z";
  Require(!repository.SaveDocument(document).error,
          "file repository should save a trashed document");

  const auto trashed_load = repository.LoadDocument("trash-page");
  Require(trashed_load.document.has_value(), "the trashed document should still load");
  Require(trashed_load.document->metadata.trashed_at.has_value(),
          "trashed_at should round-trip through LoadDocument");
  Require(*trashed_load.document->metadata.trashed_at == "2026-08-03T12:00:00.000Z",
          "trashed_at should round-trip with its exact timestamp value");

  const auto trashed_list = repository.ListDocuments();
  Require(!trashed_list.error, "listing a trashed document should still succeed");
  Require(trashed_list.documents.size() == 1,
          "ListDocuments() should still report the trashed document (filtering is a bridge/UI "
          "concern, not a repository one)");
  Require(trashed_list.documents.front().trashed_at.has_value(),
          "ListDocuments()'s summary should reflect the trashed state");

  document.metadata.trashed_at = std::nullopt;
  Require(!repository.SaveDocument(document).error,
          "file repository should save a restored (un-trashed) document");
  const auto restored_load = repository.LoadDocument("trash-page");
  Require(restored_load.document.has_value(), "the restored document should still load");
  Require(!restored_load.document->metadata.trashed_at.has_value(),
          "trashed_at should clear back to nullopt after restore");

  std::filesystem::remove_all(storage_directory);
}

// Reported after #78-#81: newly created Jupyter notebook/Excalidraw canvas documents appeared
// broken after saving. TestFileRepositoryRoundTripsDocumentKind above only checks the `kind`
// field round-trips; this checks the actual nbformat/Excalidraw-shaped raw_snapshot_json content
// (not the generic BlockNote-shaped fixture from MakeDocument()) survives a real disk
// save/load cycle byte-for-byte, ruling out any reflect-cpp JSON-in-JSON escaping issue specific
// to the file-based repository (as opposed to the in-memory FakeDocumentRepository used by the
// bridge-level regression tests in editor_bridge_test.cc, which already pass).
auto TestFileRepositoryRoundTripsNonWikiPageRawSnapshotContent() -> void {
  const auto storage_directory =
      std::filesystem::temp_directory_path() / "cppwiki-file-repo-raw-content-test";
  std::filesystem::remove_all(storage_directory);

  cppwiki::storage::FileDocumentRepository repository(
      cppwiki::storage::FileDocumentRepositoryOptions{.storage_directory = storage_directory});

  const auto notebook_json =
      std::string(R"({"cells":[{"cell_type":"markdown","source":["Hi"],"metadata":{}}],)"
                  R"("metadata":{},"nbformat":4,"nbformat_minor":5})");
  auto notebook_document = MakeDocument();
  notebook_document.metadata.id = "notebook-content-test";
  notebook_document.metadata.kind = cppwiki::document::DocumentKind::kJupyterNotebook;
  notebook_document.raw_snapshot_json = notebook_json;
  Require(!repository.SaveDocument(notebook_document).error,
          "file repository should save a notebook document");
  const auto loaded_notebook = repository.LoadDocument("notebook-content-test");
  Require(loaded_notebook.document.has_value(), "file repository should load the notebook back");
  Require(loaded_notebook.document->raw_snapshot_json == notebook_json,
          "notebook raw_snapshot_json must round-trip byte-for-byte through the file repository");

  const auto excalidraw_json = std::string(
      R"({"type":"excalidraw","version":2,"elements":[{"id":"el1","type":"rectangle"}],)"
      R"("appState":{"viewBackgroundColor":"#ffffff"},"files":{}})");
  auto excalidraw_document = MakeDocument();
  excalidraw_document.metadata.id = "excalidraw-content-test";
  excalidraw_document.metadata.kind = cppwiki::document::DocumentKind::kExcalidrawCanvas;
  excalidraw_document.raw_snapshot_json = excalidraw_json;
  Require(!repository.SaveDocument(excalidraw_document).error,
          "file repository should save an excalidraw document");
  const auto loaded_excalidraw = repository.LoadDocument("excalidraw-content-test");
  Require(loaded_excalidraw.document.has_value(),
          "file repository should load the excalidraw canvas back");
  Require(loaded_excalidraw.document->raw_snapshot_json == excalidraw_json,
          "excalidraw raw_snapshot_json must round-trip byte-for-byte through the file "
          "repository");

  // Issue #95: Mermaid source is saved as a normal BlockNote inline-content snapshot. Keep a
  // multi-line source in this real file-repository round trip so Enter-created newlines cannot
  // be lost through JSON-in-JSON serialization or a later load from disk.
  const auto mermaid_snapshot =
      std::string(R"([{"id":"mermaid-1","type":"mermaid","props":{},"content":[)"
                  R"({"type":"text","text":"graph TD\n  A[Start] --> B[Finish]","styles":{}}],)"
                  R"("children":[]}])");
  auto mermaid_document = MakeDocument();
  mermaid_document.metadata.id = "mermaid-content-test";
  mermaid_document.raw_snapshot_json = mermaid_snapshot;
  Require(!repository.SaveDocument(mermaid_document).error,
          "file repository should save a multi-line Mermaid snapshot");
  const auto loaded_mermaid = repository.LoadDocument("mermaid-content-test");
  Require(loaded_mermaid.document.has_value(), "file repository should load Mermaid back");
  Require(loaded_mermaid.document->raw_snapshot_json == mermaid_snapshot,
          "multi-line Mermaid raw_snapshot_json must round-trip byte-for-byte through disk");

  std::filesystem::remove_all(storage_directory);
}

// Issue #162: simulate a crash between WriteFileAtomically()'s two rename steps -- the previous
// content has already been renamed to `<page>.json.backup`, and the new content is fully written
// to `<page>.json.tmp`, but the final rename that swaps it into place never ran. Opening the
// repository (constructing FileDocumentRepository, not just calling SaveDocument/LoadDocument)
// must recover by completing that swap, so the in-flight edit isn't silently lost.
auto TestFileRepositoryCompletesInterruptedWriteFromTempFile() -> void {
  const auto storage_directory =
      std::filesystem::temp_directory_path() / "cppwiki-file-repo-crash-tmp-test";
  std::filesystem::remove_all(storage_directory);
  std::filesystem::create_directories(storage_directory / "pages");

  const auto page_path = storage_directory / "pages" / "page-1.json";
  const auto old_content = std::string(R"({"id":"page-1","title":"Old"})");
  const auto new_content = std::string(R"({"id":"page-1","title":"New"})");

  {
    std::ofstream backup_file(page_path.string() + ".backup", std::ios::binary);
    backup_file << old_content;
  }
  {
    std::ofstream temp_file(page_path.string() + ".tmp", std::ios::binary);
    temp_file << new_content;
  }
  Require(!std::filesystem::exists(page_path),
          "test setup should leave the target file itself missing, matching the crash window");

  cppwiki::storage::FileDocumentRepository repository(
      cppwiki::storage::FileDocumentRepositoryOptions{.storage_directory = storage_directory});

  Require(std::filesystem::exists(page_path),
          "opening the repository should complete the interrupted write");
  Require(!std::filesystem::exists(page_path.string() + ".tmp"),
          "the temp file should be consumed by the recovery");
  Require(!std::filesystem::exists(page_path.string() + ".backup"),
          "the stale backup should be removed once the newer content is in place");

  std::ifstream recovered(page_path, std::ios::binary);
  const auto recovered_content =
      std::string(std::istreambuf_iterator<char>(recovered), std::istreambuf_iterator<char>());
  Require(recovered_content == new_content,
          "recovery should keep the newer (fully-written) content, not the older backup");

  std::filesystem::remove_all(storage_directory);
}

// Crash right after WriteFileAtomically() renamed the target to `.backup`, with no `.tmp` file to
// recover (e.g. the temp write step itself never reached disk before the kill). The only
// recoverable content is the backup -- restore it rather than leaving the page missing entirely.
auto TestFileRepositoryRestoresFromBackupWhenNoTempFileExists() -> void {
  const auto storage_directory =
      std::filesystem::temp_directory_path() / "cppwiki-file-repo-crash-backup-test";
  std::filesystem::remove_all(storage_directory);
  std::filesystem::create_directories(storage_directory / "pages");

  const auto page_path = storage_directory / "pages" / "page-1.json";
  const auto backed_up_content = std::string(R"({"id":"page-1","title":"Backed Up"})");
  {
    std::ofstream backup_file(page_path.string() + ".backup", std::ios::binary);
    backup_file << backed_up_content;
  }

  cppwiki::storage::FileDocumentRepository repository(
      cppwiki::storage::FileDocumentRepositoryOptions{.storage_directory = storage_directory});

  Require(std::filesystem::exists(page_path),
          "opening the repository should restore the page from its backup");
  Require(!std::filesystem::exists(page_path.string() + ".backup"),
          "the backup should be consumed by the restore");

  std::ifstream recovered(page_path, std::ios::binary);
  const auto recovered_content =
      std::string(std::istreambuf_iterator<char>(recovered), std::istreambuf_iterator<char>());
  Require(recovered_content == backed_up_content,
          "recovery should restore exactly the backed-up content");

  std::filesystem::remove_all(storage_directory);
}

// Crash after the final rename completed but before WriteFileAtomically() removed the now-stale
// backup: the target already holds the newest content, so recovery must only clean up the leftover
// backup, never restore it (which would silently revert the page to its older content).
auto TestFileRepositoryCleansUpStaleBackupWithoutOverwritingNewerTarget() -> void {
  const auto storage_directory =
      std::filesystem::temp_directory_path() / "cppwiki-file-repo-crash-cleanup-test";
  std::filesystem::remove_all(storage_directory);
  std::filesystem::create_directories(storage_directory / "pages");

  const auto page_path = storage_directory / "pages" / "page-1.json";
  const auto current_content = std::string(R"({"id":"page-1","title":"Current"})");
  const auto stale_backup_content = std::string(R"({"id":"page-1","title":"Stale"})");
  {
    std::ofstream target_file(page_path, std::ios::binary);
    target_file << current_content;
  }
  {
    std::ofstream backup_file(page_path.string() + ".backup", std::ios::binary);
    backup_file << stale_backup_content;
  }

  cppwiki::storage::FileDocumentRepository repository(
      cppwiki::storage::FileDocumentRepositoryOptions{.storage_directory = storage_directory});

  Require(!std::filesystem::exists(page_path.string() + ".backup"),
          "the stale backup should be cleaned up");

  std::ifstream target(page_path, std::ios::binary);
  const auto target_content =
      std::string(std::istreambuf_iterator<char>(target), std::istreambuf_iterator<char>());
  Require(target_content == current_content,
          "the already-current target must not be overwritten by a stale backup");

  std::filesystem::remove_all(storage_directory);
}

// Issue #167: a page file that exists but fails to parse (corrupted/unparseable JSON) must not
// take down ListDocuments() for the rest of the workspace, and must not just silently vanish
// either -- it should come back as a placeholder DocumentSummary the caller can recognize and
// show as an error in the tree, instead of the page disappearing with no trace.
auto TestFileRepositoryReportsCorruptedDocumentAsPlaceholderInsteadOfHidingIt() -> void {
  const auto storage_directory =
      std::filesystem::temp_directory_path() / "cppwiki-file-repo-corrupted-test";
  std::filesystem::remove_all(storage_directory);

  cppwiki::storage::FileDocumentRepository repository(
      cppwiki::storage::FileDocumentRepositoryOptions{.storage_directory = storage_directory});

  auto healthy_document = MakeDocument();
  healthy_document.metadata.id = "healthy-page";
  Require(!repository.SaveDocument(healthy_document).error,
          "file repository should save the healthy document");

  // Write the corrupted page directly to disk (not through SaveDocument/WriteFileAtomically),
  // simulating disk-level corruption rather than an interrupted write.
  const auto corrupted_page_path = storage_directory / "pages" / "corrupted-page.json";
  {
    std::ofstream corrupted_file(corrupted_page_path, std::ios::binary);
    corrupted_file << "{not valid json";
  }

  const auto list_result = repository.ListDocuments();
  Require(!list_result.error, "listing documents should still succeed with a corrupted entry");
  Require(list_result.documents.size() == 2,
          "the healthy document and a placeholder for the corrupted one should both be listed");

  const auto healthy_summary = std::ranges::find_if(
      list_result.documents, [](const auto& doc) { return doc.id == "healthy-page"; });
  Require(healthy_summary != list_result.documents.end(),
          "the healthy document should still be listed");
  Require(!healthy_summary->is_corrupted, "the healthy document should not be marked corrupted");

  const auto corrupted_summary = std::ranges::find_if(
      list_result.documents, [](const auto& doc) { return doc.id == "corrupted-page"; });
  Require(corrupted_summary != list_result.documents.end(),
          "the corrupted document should appear as a placeholder, not be silently dropped");
  Require(corrupted_summary->is_corrupted,
          "the corrupted document's placeholder should be flagged as corrupted");
  Require(corrupted_summary->load_error.has_value(),
          "the corrupted document's placeholder should carry the underlying load error");

  const auto load_result = repository.LoadDocument("corrupted-page");
  Require(!load_result.document.has_value(),
          "loading the corrupted document directly should still fail");
  Require(load_result.error.has_value(),
          "loading the corrupted document directly should still report the error");

  std::filesystem::remove_all(storage_directory);
}

// Issue #166: a revision is a standalone record keyed by its own id (not nested under its
// document), round-tripping through the file repository like any other stored record, and
// ListDocumentRevisions() must return only the requested document's revisions, newest first.
auto TestFileRepositoryRevisionLifecycle() -> void {
  const auto storage_directory =
      std::filesystem::temp_directory_path() / "cppwiki-file-repo-revision-test";
  std::filesystem::remove_all(storage_directory);

  cppwiki::storage::FileDocumentRepository repository(
      cppwiki::storage::FileDocumentRepositoryOptions{.storage_directory = storage_directory});

  const auto MakeRevision = [](std::string id, std::string document_id, std::string saved_at) {
    return cppwiki::storage::DocumentRevisionRecord{
        .id = std::move(id),
        .document_id = std::move(document_id),
        .workspace_id = "engineering",
        .raw_snapshot_json = R"({"id":"page-1","schema_version":1,"blocks":[]})",
        .title = "Old title",
        .saved_at = std::move(saved_at),
    };
  };

  Require(!repository.SaveDocumentRevision(MakeRevision("rev-1", "page-1", "2026-08-01T10:00:00Z"))
               .error,
          "file repository should save a revision");
  Require(!repository.SaveDocumentRevision(MakeRevision("rev-2", "page-1", "2026-08-02T10:00:00Z"))
               .error,
          "file repository should save a second revision for the same document");
  Require(
      !repository.SaveDocumentRevision(MakeRevision("rev-other", "page-2", "2026-08-01T10:00:00Z"))
           .error,
      "file repository should save a revision for a different document");

  const auto listed = repository.ListDocumentRevisions("page-1");
  Require(!listed.error, "listing revisions should succeed");
  Require(listed.revisions.size() == 2, "only page-1's revisions should be returned, not page-2's");
  Require(listed.revisions.front().id == "rev-2",
          "revisions should be sorted newest first by saved_at");
  Require(listed.revisions.front().title == "Old title",
          "revision fields should round-trip through disk");

  Require(!repository.DeleteDocumentRevision("rev-1").error,
          "file repository should delete a revision");
  const auto listed_after_delete = repository.ListDocumentRevisions("page-1");
  Require(!listed_after_delete.error, "listing revisions after a delete should succeed");
  Require(listed_after_delete.revisions.size() == 1,
          "the deleted revision should no longer be listed");

  std::filesystem::remove_all(storage_directory);
}

// Issue #166: permanently deleting a document (not soft-deleting it via trash) must also clean
// up its revision history -- otherwise revision files leak forever with nothing left to restore
// them onto.
auto TestFileRepositoryDeleteDocumentCleansUpItsRevisions() -> void {
  const auto storage_directory =
      std::filesystem::temp_directory_path() / "cppwiki-file-repo-revision-cleanup-test";
  std::filesystem::remove_all(storage_directory);

  cppwiki::storage::FileDocumentRepository repository(
      cppwiki::storage::FileDocumentRepositoryOptions{.storage_directory = storage_directory});

  auto document = MakeDocument();
  Require(!repository.SaveDocument(document).error, "file repository should save the document");
  Require(!repository
               .SaveDocumentRevision(cppwiki::storage::DocumentRevisionRecord{
                   .id = "rev-1",
                   .document_id = "page-1",
                   .workspace_id = "engineering",
                   .raw_snapshot_json = document.raw_snapshot_json,
                   .title = "File Repo Page",
                   .saved_at = "2026-08-01T10:00:00Z",
               })
               .error,
          "file repository should save a revision for the document");

  Require(!repository.DeleteDocument("page-1").error,
          "file repository should permanently delete the document");

  const auto revisions_after_delete = repository.ListDocumentRevisions("page-1");
  Require(!revisions_after_delete.error,
          "listing revisions for a deleted document should still succeed");
  Require(revisions_after_delete.revisions.empty(),
          "deleting a document should also delete its revisions");

  std::filesystem::remove_all(storage_directory);
}

auto TestFileRepositoryAttachmentLifecycle() -> void {
  const auto storage_directory =
      std::filesystem::temp_directory_path() / "cppwiki-file-repo-attachment-test";
  std::filesystem::remove_all(storage_directory);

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

  {
    cppwiki::storage::FileDocumentRepository repository(
        cppwiki::storage::FileDocumentRepositoryOptions{.storage_directory = storage_directory});
    Require(!repository.SaveAttachment(attachment).error,
            "file repository must save attachment metadata and bytes");
  }

  cppwiki::storage::FileDocumentRepository reopened_repository(
      cppwiki::storage::FileDocumentRepositoryOptions{.storage_directory = storage_directory});
  const auto loaded =
      reopened_repository.LoadAttachment(attachment.metadata.id, attachment.metadata.workspace_id);
  Require(!loaded.error, "saved attachment must load after repository restart");
  Require(loaded.attachment.has_value(), "saved attachment must be returned");
  Require(loaded.attachment->metadata.filename == attachment.metadata.filename,
          "attachment filename must round-trip");
  Require(loaded.attachment->metadata.mime_type == attachment.metadata.mime_type,
          "attachment MIME type must round-trip");
  Require(loaded.attachment->bytes == attachment.bytes, "attachment bytes must round-trip");

  const auto wrong_workspace =
      reopened_repository.LoadAttachment(attachment.metadata.id, "another-workspace");
  Require(!wrong_workspace.attachment.has_value(),
          "attachment must not be readable from another workspace");
  Require(wrong_workspace.error.has_value() &&
              wrong_workspace.error->code == cppwiki::storage::RepositoryErrorCode::kReadFailed,
          "wrong workspace must fail as a missing attachment");

  const auto listed = reopened_repository.ListAttachments(attachment.metadata.workspace_id);
  Require(!listed.error, "listing attachments must succeed");
  Require(listed.attachments.size() == 1, "workspace must list its attachment");
  Require(listed.attachments.front().id == attachment.metadata.id,
          "listed attachment ID must match");

  std::filesystem::remove_all(storage_directory);
}

// Issue #185: knowledge records are first-class, workspace-scoped records. They must survive a
// repository restart independently of their page content, and a permanent page deletion must
// remove only values and relations that refer to that page.
auto TestFileRepositoryKnowledgeRecordLifecycle() -> void {
  const auto storage_directory =
      std::filesystem::temp_directory_path() / "cppwiki-file-repo-knowledge-record-test";
  std::filesystem::remove_all(storage_directory);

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
      .group_name = std::nullopt,
      .value_kind = cppwiki::knowledge::PropertyValueKind::kSelect,
      .options = {"Draft", "Approved"},
      .state = cppwiki::knowledge::RecordState::kActive,
      .audit = audit,
  };
  const cppwiki::knowledge::RelationType relation_type{
      .id = "relation-depends-on",
      .workspace_id = "engineering",
      .name = "Depends on",
      .inverse_name = "Required by",
      .direction = cppwiki::knowledge::RelationDirection::kDirected,
      .state = cppwiki::knowledge::RecordState::kActive,
      .audit = audit,
  };

  {
    cppwiki::storage::FileDocumentRepository repository(
        cppwiki::storage::FileDocumentRepositoryOptions{.storage_directory = storage_directory});
    Require(!repository.SavePropertyDefinition(property).error,
            "file repository should save a property definition");
    Require(!repository
                 .SavePagePropertyValue(cppwiki::knowledge::PagePropertyValue{
                     .id = "property-value-auth-status",
                     .workspace_id = "engineering",
                     .page_id = "page-auth",
                     .property_definition_id = "property-status",
                     .values = {"Draft"},
                     .audit = audit,
                 })
                 .error,
            "file repository should save a page property value");
    Require(!repository.SaveRelationType(relation_type).error,
            "file repository should save a relation type");
    Require(!repository
                 .SavePageRelation(cppwiki::knowledge::PageRelation{
                     .id = "relation-auth-api",
                     .workspace_id = "engineering",
                     .relation_type_id = "relation-depends-on",
                     .source_page_id = "page-auth",
                     .target_page_id = "page-api",
                     .audit = audit,
                 })
                 .error,
            "file repository should save a page relation");
  }

  cppwiki::storage::FileDocumentRepository reopened_repository(
      cppwiki::storage::FileDocumentRepositoryOptions{.storage_directory = storage_directory});
  const auto properties = reopened_repository.ListPropertyDefinitions("engineering");
  Require(!properties.error && properties.definitions.size() == 1,
          "property definitions should survive repository restart");
  Require(properties.definitions.front().name == "Status",
          "property definition fields should round-trip");
  const auto property_values =
      reopened_repository.ListPagePropertyValues("engineering", "page-auth");
  Require(!property_values.error && property_values.values.size() == 1,
          "page property values should survive repository restart");
  const auto relation_types = reopened_repository.ListRelationTypes("engineering");
  Require(!relation_types.error && relation_types.relation_types.size() == 1,
          "relation types should survive repository restart");
  const auto relations = reopened_repository.ListPageRelations("engineering", "page-auth");
  Require(!relations.error && relations.relations.size() == 1,
          "relations should be returned for either endpoint page");

  Require(!reopened_repository.DeleteKnowledgeForPage("engineering", "page-auth").error,
          "permanent page deletion cleanup should succeed");
  Require(reopened_repository.ListPagePropertyValues("engineering", "page-auth").values.empty(),
          "page cleanup should delete its property values");
  Require(reopened_repository.ListPageRelations("engineering", "page-auth").relations.empty(),
          "page cleanup should delete its relations");
  Require(reopened_repository.ListPropertyDefinitions("engineering").definitions.size() == 1,
          "page cleanup must preserve workspace property definitions");
  Require(reopened_repository.ListRelationTypes("engineering").relation_types.size() == 1,
          "page cleanup must preserve workspace relation types");

  std::filesystem::remove_all(storage_directory);
}

// Engineering Context Artifact Model Contract (#201, issue #230): RepositoryArtifact/AgentRun/
// ResultReference follow the same save-then-reopen round-trip and delete contract exercised
// above for the pre-existing knowledge record types.
auto TestFileRepositoryArtifactRecordLifecycle() -> void {
  const auto storage_directory =
      std::filesystem::temp_directory_path() / "cppwiki-file-repo-artifact-record-test";
  std::filesystem::remove_all(storage_directory);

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
      .state = cppwiki::knowledge::RecordState::kActive,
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
      .completed_at = std::nullopt,
      .audit = audit,
  };
  const cppwiki::knowledge::ResultReference result_reference{
      .id = "result-1",
      .workspace_id = "engineering",
      .agent_run_id = "run-a",
      .kind = cppwiki::knowledge::ResultReferenceKind::kGitRef,
      .locator = "refs/heads/agent/run-a-result",
      .summary = std::nullopt,
      .created_at = "2026-09-17T10:00:00Z",
      .created_by = "system",
  };

  {
    cppwiki::storage::FileDocumentRepository repository(
        cppwiki::storage::FileDocumentRepositoryOptions{.storage_directory = storage_directory});
    Require(!repository.SaveRepositoryArtifact(repository_artifact).error,
            "file repository should save a repository artifact");
    Require(!repository.SaveAgentRun(agent_run).error,
            "file repository should save an agent run");
    Require(!repository.SaveResultReference(result_reference).error,
            "file repository should save a result reference");
  }

  cppwiki::storage::FileDocumentRepository reopened_repository(
      cppwiki::storage::FileDocumentRepositoryOptions{.storage_directory = storage_directory});
  const auto repositories = reopened_repository.ListRepositoryArtifacts("engineering");
  Require(!repositories.error && repositories.artifacts.size() == 1,
          "repository artifacts should survive repository restart");
  Require(repositories.artifacts.front().remote_url == "git@github.com:Artem535/CppWiki.git",
          "repository artifact fields should round-trip");

  const auto runs = reopened_repository.ListAgentRuns("engineering");
  Require(!runs.error && runs.runs.size() == 1, "agent runs should survive repository restart");
  Require(runs.runs.front().status == cppwiki::knowledge::AgentRunStatus::kRunning,
          "agent run fields should round-trip");

  const auto references = reopened_repository.ListResultReferences("engineering", "run-a");
  Require(!references.error && references.references.size() == 1,
          "result references should survive repository restart");
  Require(references.references.front().locator == "refs/heads/agent/run-a-result",
          "result reference fields should round-trip");

  Require(!reopened_repository.DeleteResultReference("result-1").error,
          "deleting a result reference should succeed");
  Require(reopened_repository.ListResultReferences("engineering", "run-a").references.empty(),
          "deleted result reference must not be listed");
  Require(!reopened_repository.DeleteAgentRun("run-a").error,
          "deleting an agent run should succeed");
  Require(reopened_repository.ListAgentRuns("engineering").runs.empty(),
          "deleted agent run must not be listed");
  Require(!reopened_repository.DeleteRepositoryArtifact("repo-cppwiki").error,
          "deleting a repository artifact should succeed");
  Require(reopened_repository.ListRepositoryArtifacts("engineering").artifacts.empty(),
          "deleted repository artifact must not be listed");

  std::filesystem::remove_all(storage_directory);
}

auto TestFileContextPackRecordLifecycle() -> void {
  const auto storage_directory =
      std::filesystem::temp_directory_path() / "cppwiki-file-context-pack-record-test";
  std::filesystem::remove_all(storage_directory);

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
    cppwiki::storage::FileDocumentRepository repository(
        cppwiki::storage::FileDocumentRepositoryOptions{.storage_directory = storage_directory});
    Require(!repository.SaveContextPack(context_pack).error,
            "file repository should save a context pack");
  }

  cppwiki::storage::FileDocumentRepository reopened_repository(
      cppwiki::storage::FileDocumentRepositoryOptions{.storage_directory = storage_directory});
  const auto packs = reopened_repository.ListContextPacks("engineering", "page-task-a");
  Require(!packs.error && packs.packs.size() == 1,
          "context packs should survive repository restart");
  Require(packs.packs.front().task_intent == "Fix the login bug",
          "context pack fields should round-trip");
  Require(packs.packs.front().items.size() == 1 &&
              packs.packs.front().items.front().artifact_id == "page-auth",
          "context pack items should round-trip");

  Require(!reopened_repository.DeleteContextPack("pack-a").error,
          "deleting a context pack should succeed");
  Require(reopened_repository.ListContextPacks("engineering", "page-task-a").packs.empty(),
          "deleted context pack must not be listed");

  std::filesystem::remove_all(storage_directory);
}

// Issue #232: FilePageRelationDto never carried PageRelation's source_kind/target_kind
// (ArtifactKind) fields added in #225, so a relation file written with non-default kinds would
// silently come back as ArtifactKind::kPage on the next load. Write the file directly (rather
// than through SavePageRelation, which today still rejects non-page endpoints) to exercise the
// DTO round-trip itself.
auto TestFileRepositoryRoundTripsPageRelationArtifactKind() -> void {
  const auto storage_directory =
      std::filesystem::temp_directory_path() / "cppwiki-file-repo-relation-artifact-kind-test";
  std::filesystem::remove_all(storage_directory);
  std::filesystem::create_directories(storage_directory / "page-relations");

  const auto relation_path = storage_directory / "page-relations" / "relation-cross-kind.json";
  {
    std::ofstream relation_file(relation_path, std::ios::binary);
    relation_file << R"({
      "id": "relation-cross-kind",
      "workspace_id": "engineering",
      "relation_type_id": "relation-depends-on",
      "source_page_id": "page-auth",
      "target_page_id": "page-api",
      "source_kind": 1,
      "target_kind": 2,
      "audit": {
        "created_at": "2026-09-08T10:00:00Z",
        "updated_at": "2026-09-08T10:00:00Z",
        "created_by": "tester",
        "updated_by": "tester"
      }
    })";
  }

  cppwiki::storage::FileDocumentRepository repository(
      cppwiki::storage::FileDocumentRepositoryOptions{.storage_directory = storage_directory});
  const auto relations = repository.ListPageRelations("engineering", "page-auth");
  Require(!relations.error, "loading a page relation with non-page artifact kinds should succeed");
  Require(relations.relations.size() == 1, "the page relation should be loaded");
  const auto& relation = relations.relations.front();
  Require(relation.source_kind == cppwiki::knowledge::ArtifactKind::kRepository,
          "source_kind should round-trip instead of resetting to ArtifactKind::kPage");
  Require(relation.target_kind == cppwiki::knowledge::ArtifactKind::kAgentRun,
          "target_kind should round-trip instead of resetting to ArtifactKind::kPage");

  std::filesystem::remove_all(storage_directory);
}

}  // namespace

auto main() -> int {
  TestFileRepositoryPersistsDocumentsAndConflicts();
  TestFileRepositoryRoundTripsDocumentKind();
  TestFileRepositoryLoadsRecordsWrittenBeforeTheKindRegistry();
  TestFileRepositoryRoundTripsTrashedAt();
  TestFileRepositoryRoundTripsNonWikiPageRawSnapshotContent();
  TestFileRepositoryCompletesInterruptedWriteFromTempFile();
  TestFileRepositoryRestoresFromBackupWhenNoTempFileExists();
  TestFileRepositoryCleansUpStaleBackupWithoutOverwritingNewerTarget();
  TestFileRepositoryReportsCorruptedDocumentAsPlaceholderInsteadOfHidingIt();
  TestFileRepositoryRevisionLifecycle();
  TestFileRepositoryDeleteDocumentCleansUpItsRevisions();
  TestFileRepositoryAttachmentLifecycle();
  TestFileRepositoryKnowledgeRecordLifecycle();
  TestFileRepositoryArtifactRecordLifecycle();
  TestFileContextPackRecordLifecycle();
  TestFileRepositoryRoundTripsPageRelationArtifactKind();
  spdlog::info("cppwiki_file_document_repository_tests passed");
  return EXIT_SUCCESS;
}
