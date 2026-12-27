#ifndef CPPWIKI_EDITOR_BRIDGE_H
#define CPPWIKI_EDITOR_BRIDGE_H

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <QVariant>
#include <cstdint>
#include <memory>
#include <optional>

#include "document/document.h"
#include "knowledge/knowledge_record.h"
#include "storage/attachment.h"
#include "sync/sync_state_provider.h"

class QNetworkAccessManager;
class QNetworkReply;
class QUrl;
class QByteArray;

namespace cppwiki::storage {
class LocalDocumentRepository;
}

namespace cppwiki::auth {
class AiApiKeyStore;
}

namespace cppwiki::bridge {

class QEditorBridge final : public QObject {
  Q_OBJECT

 public:
  explicit QEditorBridge(QObject* parent = nullptr);

  // Set the document repository for persistence operations.
  void SetRepository(std::shared_ptr<storage::LocalDocumentRepository> repository);
  void SetSyncStateProvider(const sync::SyncStateProvider* provider);
  void SetPendingDocumentAccess(bool editable, QString lock_owner = {},
                                QString access_message = {});
  void SetCurrentDocumentAccess(bool editable, QString lock_owner = {},
                                QString access_message = {});
  // Marks whether the currently open document has an unresolved sync conflict.
  // Independent of the lock-based access gate above (see ADR-013): a document
  // can be simultaneously unlocked and conflicted, and mutations must be
  // rejected for either reason.
  void SetCurrentDocumentConflicted(bool has_conflict);
  void SetCurrentAuthorId(QString author_id);
  // A human-readable counterpart to SetCurrentAuthorId() (see
  // gui::page_helpers::EffectiveAuthorDisplayName) for UI labels -- e.g. the "Owner" property
  // seeded on new documents -- that should show a name rather than an opaque OIDC subject claim.
  void SetCurrentAuthorDisplayName(QString author_display_name);
  void SetCurrentWorkspaceId(QString workspace_id);

  // AI transport wiring (ADR-012 + addendum). Selects the server-mediated
  // backend when `backend_enabled` and `backend_base_url` are set; otherwise
  // startAiRequest() falls back to the local-key path via `key_store`
  // (never both, never a direct-fetch path from JS).
  void SetAiTransportConfig(bool backend_enabled, QString backend_base_url,
                            QString backend_access_token);
  // Toggles the server-mediated AI route without touching the cached backend base URL or
  // access token. Used when the user changes Settings > AI while already connected.
  void SetAiBackendRoutingEnabled(bool backend_enabled);
  // Local-key fallback provider configuration (ADR-012 addendum): an OpenAI-compatible base URL
  // (or a full /chat/completions endpoint) and the model name used for direct provider calls.
  // Empty values fall back to constants::kAiDefaultBaseUrl / kAiDefaultModel.
  void SetLocalAiProvider(QString base_url, QString model, bool disable_thinking);
  void SetAiApiKeyStore(auth::AiApiKeyStore* key_store);
  // Mirrors ProgramSettings::AiFeaturesEnabled()/AiAutocompleteEnabled()/
  // AiInlineSuggestionsEnabled(); the JS side reads these from getBridgeInfo()
  // to decide whether to render the AI toolbar button / slash-menu items /
  // ghost-text extension at all. `inline_suggestions_enabled` is a separate
  // opt-in (issue #59), independent of `features_enabled`.
  void SetAiFeatureFlags(bool features_enabled, bool autocomplete_enabled,
                         bool inline_suggestions_enabled);
  void RequestOpenDocument(const QString& page_id);
  void ClearCurrentDocumentSelection();
  // Stashes raw Markdown text to be converted to BlockNote blocks by the frontend the next
  // time `page_id` is loaded (see openDocument()) — one-shot, consumed on first load. Used by
  // Page::ImportDocumentAsNewFile() when importing a .md/.markdown file: the new wikiPage
  // document is created empty (this bridge has no Markdown parser), and the JS side converts
  // the stashed text via BlockNoteEditor::tryParseMarkdownToBlocks() once it observes the
  // "pendingMarkdownImport" field on the documentLoaded payload.
  void StashPendingMarkdownImport(const QString& page_id, const QString& markdown_text);
  [[nodiscard]] QVariantMap listDocumentsInWorkspace(const QString& workspace_id);
  // `kind` is the DocumentKind key (see document::ToDocumentKindKey/DocumentKindFromKey),
  // e.g. "wikiPage" (default), "jupyterNotebook", "excalidrawCanvas". Unrecognized/empty
  // values fall back to "wikiPage".
  [[nodiscard]] QVariantMap createDocumentInWorkspace(
      const QString& workspace_id, const QString& kind = QStringLiteral("wikiPage"));
  [[nodiscard]] QVariantMap createChildDocumentInWorkspace(
      const QString& workspace_id, const QString& parent_id,
      const QString& kind = QStringLiteral("wikiPage"));
  // Writes `raw_content` as the persisted raw snapshot for `page_id` directly, without
  // requiring it to be the currently-open document — unlike updateSnapshot(), which rejects
  // exactly that (see its doc comment) to guard against JS's async debounced-save race. Used by
  // Page::ImportDocumentAsNewFile() to seed a freshly created document's content before it has
  // ever been opened (there is no "current document" to match yet). `page_id`'s own kind (read
  // from its metadata, not current_page_kind_) drives DocumentValidator, the same validation
  // updateSnapshot() applies to the currently-open document's non-wikiPage content.
  [[nodiscard]] QVariantMap SeedNewDocumentRawContent(const QString& page_id,
                                                      const QString& raw_content);

  Q_INVOKABLE QVariantMap getBridgeInfo();
  Q_INVOKABLE QVariantMap getInitialDocument();
  Q_INVOKABLE QVariantMap listDocuments();
  Q_INVOKABLE QVariantMap createDocument();
  Q_INVOKABLE QVariantMap createChildDocument(const QString& parent_id,
                                              const QString& kind = QStringLiteral("wikiPage"));
  Q_INVOKABLE QVariantMap renameDocument(const QString& page_id, const QString& title);
  QVariantMap updateDocumentPlacement(const QString& page_id, const QString& parent_id,
                                      bool has_parent_id, int sort_order);
  // Issue #165: soft-delete (moves page_id and its descendants to the trash) -- see
  // restoreDocument()/permanentlyDeleteDocument()/listTrash()/emptyTrash() below.
  QVariantMap deleteDocument(const QString& page_id);
  QVariantMap restoreDocument(const QString& page_id);
  QVariantMap permanentlyDeleteDocument(const QString& page_id);
  QVariantMap listTrash();
  QVariantMap emptyTrash();
  // Issue #166: revision history. listDocumentRevisions() works for any page_id, not just the
  // currently open one (matches the trash dialog's pattern of operating on ids directly).
  // restoreDocumentRevision() applies the same lock/conflict guards as updateSnapshot() when the
  // target happens to be the currently open document.
  QVariantMap listDocumentRevisions(const QString& page_id);
  QVariantMap restoreDocumentRevision(const QString& page_id, const QString& revision_id);
  Q_INVOKABLE QVariantMap loadDocument(const QString& page_id);
  Q_INVOKABLE QVariantMap openDocument(const QString& page_id);
  Q_INVOKABLE QVariantMap listPropertyDefinitions(const QString& workspace_id);
  Q_INVOKABLE QVariantMap savePropertyDefinition(const QVariantMap& definition);
  Q_INVOKABLE QVariantMap retirePropertyDefinition(const QString& definition_id);
  Q_INVOKABLE QVariantMap listPagePropertyValues(const QString& workspace_id,
                                                 const QString& page_id);
  Q_INVOKABLE QVariantMap savePagePropertyValue(const QVariantMap& value);
  Q_INVOKABLE QVariantMap deletePagePropertyValue(const QString& value_id);
  // `page_id` must match the currently open document (current_page_id_); a mismatch is
  // rejected with a "stale_document" error rather than silently applied. This closes a real
  // corruption path: JS schedules saves on a debounce/async chain, and if the open document
  // changes before that save actually reaches this method, an implicit "whatever's current"
  // write would silently land on the wrong (newly opened) document instead of being dropped.
  Q_INVOKABLE QVariantMap updateSnapshot(const QString& page_id, const QString& snapshot_json);

  // Native file export/import (issue #82). Kind-agnostic: `content` is whatever
  // JSON-serialized text the caller wants written verbatim (e.g. nbformat JSON for
  // "jupyterNotebook", Excalidraw scene JSON for "excalidrawCanvas") — this method does not
  // interpret it. Shows a native QFileDialog save dialog; returns a "cancelled" error if the
  // user dismisses it without choosing a path, so callers can distinguish "user cancelled"
  // from "write failed". Exists specifically so CppWiki never needs to expose Excalidraw's/
  // Chromium's own File System Access API-backed save-to-disk affordance in this embedding
  // (see page.cc's fileSystemAccessRequested handling — reproduced (2026-07-20): calling
  // window.showSaveFilePicker() from JS here terminates the whole application, not just the
  // page).
  Q_INVOKABLE QVariantMap exportTextToFile(const QString& suggested_file_name,
                                           const QString& name_filter, const QString& content);
  // Mirrors exportTextToFile() for reading: shows a native QFileDialog open dialog and returns
  // the chosen file's raw text content. Returns a "cancelled" error if the user dismisses the
  // dialog. Validation of `content`'s shape (nbformat/Excalidraw scene JSON) is left to the
  // caller, matching updateSnapshot()'s existing well-formedness-only checks for non-wikiPage
  // kinds.
  Q_INVOKABLE QVariantMap importTextFromFile(const QString& name_filter);
  Q_INVOKABLE QVariantMap beginAttachmentUpload(const QVariantMap& metadata);
  // QWebChannel messages are JSON. Accept an explicit Base64 chunk rather than relying on an
  // undocumented JavaScript-to-QByteArray conversion; decoded bytes remain bounded to 256 KiB.
  Q_INVOKABLE QVariantMap appendAttachmentChunk(const QString& upload_id,
                                                const QString& base64_bytes);
  Q_INVOKABLE QVariantMap completeAttachmentUpload(const QString& upload_id);
  Q_INVOKABLE QVariantMap cancelAttachmentUpload(const QString& upload_id);
  Q_INVOKABLE QVariantMap saveAttachmentToFile(const QString& attachment_id);
  Q_INVOKABLE QVariantMap pasteClipboardAttachment();

  // Starts an AI request (rewrite or autocomplete, per ADR-010's MVP scope)
  // and returns a request id immediately; the actual provider call happens
  // asynchronously and its result streams back via the ai* signals below.
  // `mode` is "rewrite" or "autocomplete". This never performs a fetch from
  // JS: the request always originates from this C++ method (ADR-012).
  //
  // `tool_name`/`tool_schema_json` are optional (empty when not used). When
  // both are non-empty, xl-ai wants a structured tool-call response matching
  // the given JSON Schema (see issue #65): the provider is called in
  // tool-calling/JSON mode and the parsed arguments are relayed via
  // aiToolCallReceived() instead of aiChunkReceived()/plain text.
  Q_INVOKABLE QString startAiRequest(const QString& prompt, const QString& context_text,
                                     const QString& mode, const QString& tool_name = {},
                                     const QString& tool_schema_json = {});

 signals:
  // AI streaming relay (ADR-012): chunks of the AI provider's response,
  // relayed one at a time because a bridge signal cannot expose a native
  // ReadableStream to JS.
  void aiChunkReceived(const QString& request_id, const QString& chunk);
  // Emitted instead of aiChunkReceived when startAiRequest() was called with
  // a tool schema and the provider replied with a structured tool call.
  // `arguments_json` is the tool call's arguments, JSON-stringified.
  void aiToolCallReceived(const QString& request_id, const QString& tool_name,
                          const QString& arguments_json);
  void aiRequestCompleted(const QString& request_id);
  void aiRequestFailed(const QString& request_id, const QString& error);
  void documentOpenRequested(const QString& pageId);
  void documentLoaded(const QVariantMap& document);
  void documentLoadFailed(const QString& pageId, const QString& message);
  void documentSelectionCleared();
  void exportCurrentDocumentRequested();
  void documentAccessChanged(bool editable, const QString& lock_owner,
                             const QString& access_message);

  // Emitted when document save status changes (for UI feedback).
  void saveStatusChanged(const QString& pageId, bool success, const QString& message);

  // Native -> JS: the native PropertiesStripWidget's "Properties" button (see
  // gui/properties_strip_widget.cc) lives in MainWindow's chrome, not this web page, so it opens
  // the JS-side PropertiesDrawer through this signal instead of a local button click.
  void openPropertiesDrawerRequested();
  // JS -> native: emitted after a property definition, page value, or relation mutation
  // succeeds, so PropertiesStripWidget can refresh its chip row without JS having to call back
  // in through a dedicated "notify" method -- the same Q_INVOKABLE calls that make the change
  // already run on this object.
  void propertiesChanged();

 private:
  // Returns a document_read_only error envelope if `page_id` refers to the currently
  // open document and that document is locked/read-only; otherwise returns std::nullopt.
  // Mirrors the gate applied in updateSnapshot() so rename/move/delete cannot bypass
  // the lock model that mutations through the editor are subject to.
  [[nodiscard]] std::optional<QVariantMap> RejectIfCurrentDocumentLocked(
      const QString& page_id) const;

  // Returns a document_read_only error envelope if `page_id` refers to the currently
  // open document and that document has an unresolved sync conflict; otherwise
  // returns std::nullopt. Independent of RejectIfCurrentDocumentLocked() (see ADR-013).
  [[nodiscard]] std::optional<QVariantMap> RejectIfCurrentDocumentConflicted(
      const QString& page_id) const;

  void StartServerMediatedAiRequest(const QString& request_id, const QString& prompt,
                                    const QString& context_text, const QString& mode,
                                    const QString& tool_name, const QString& tool_schema_json);
  void StartLocalKeyAiRequest(const QString& request_id, const QString& prompt,
                              const QString& context_text, const QString& mode,
                              const QString& tool_name, const QString& tool_schema_json);
  void CallProviderAndRelay(const QString& request_id, const QUrl& url, const QByteArray& body,
                            const QString& auth_header_value, const QString& tool_name);
  void EmitChunkedCompletion(const QString& request_id, const QString& full_text);

  bool pending_document_editable_ = true;
  bool current_document_editable_ = true;
  bool current_document_has_conflict_ = false;
  QString pending_lock_owner_;
  QString current_lock_owner_;
  QString pending_access_message_;
  QString current_access_message_;
  std::shared_ptr<storage::LocalDocumentRepository> repository_;
  const sync::SyncStateProvider* sync_state_provider_ = nullptr;
  QString current_page_id_;
  // Kind of the currently open document (ADR-017), set from PageMetadata.kind in loadDocument().
  // updateSnapshot() branches on this: kWikiPage keeps the existing BlockNote block-array
  // validation/persistence path; other kinds (nbformat/Excalidraw, #52/#53) persist the raw
  // snapshot JSON as-is, validated as their descriptor declares (see DocumentValidator and
  // DocumentKindDescriptor).
  document::DocumentKind current_page_kind_ = document::DocumentKind::kWikiPage;
  QString current_author_id_;
  QString current_author_display_name_;
  QString current_workspace_id_{QStringLiteral("default")};
  // See StashPendingMarkdownImport(). Keyed by page id; consumed (erased) the first time that
  // document is loaded, whether or not this bridge instance is the one that stashed it.
  QHash<QString, QString> pending_markdown_imports_;
  struct PendingAttachmentUpload {
    storage::AttachmentMetadata metadata;
    QByteArray bytes;
  };
  QHash<QString, PendingAttachmentUpload> pending_attachment_uploads_;

  bool ai_backend_enabled_ = false;
  QString ai_backend_base_url_;
  QString ai_backend_access_token_;
  QString ai_local_base_url_;
  QString ai_local_model_;
  bool ai_local_disable_thinking_ = false;
  auth::AiApiKeyStore* ai_api_key_store_ = nullptr;
  QNetworkAccessManager* network_manager_ = nullptr;
  bool ai_features_enabled_ = false;
  bool ai_autocomplete_enabled_ = false;
  bool ai_inline_suggestions_enabled_ = false;
};

}  // namespace cppwiki::bridge

#endif  // CPPWIKI_EDITOR_BRIDGE_H
