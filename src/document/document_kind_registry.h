#ifndef CPPWIKI_SRC_DOCUMENT_DOCUMENT_KIND_REGISTRY_H_
#define CPPWIKI_SRC_DOCUMENT_DOCUMENT_KIND_REGISTRY_H_

#include <QByteArray>
#include <QJsonDocument>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "document/document_kind.h"
#include "document/document_kind_editor.h"
#include "document/document_validator.h"
#include "knowledge/knowledge_record.h"

namespace cppwiki::document {

// Validates a raw snapshot of one kind: either the parsed document or an error, exactly what
// DocumentValidator::ParseAndValidateSnapshot() returns. The two strategies the built-in kinds use
// are public there, so a registered kind can reuse one of them or bring its own.
using DocumentKindValidator =
    std::function<DocumentValidator::Result(const QByteArray& snapshot_json)>;

// Builds the content of a brand-new, still-empty document of one kind.
using EmptySnapshotFactory =
    std::function<QByteArray(std::string_view document_id, std::string_view title)>;

// Extracts the searchable plain text of a stored snapshot. Empty for kinds that do not yet
// provide one.
using PlainTextExtractor = std::function<std::string(const QByteArray& snapshot_json)>;

// How the host hands a document's content to whatever edits it. Independent of the validator: the
// task kind is validated as BlockNote but still travels as raw JSON.
enum class DocumentKindPayload : std::uint8_t {
  // BlockNote JSON, validated as blocks and sent to the web editor as a block array.
  kBlockArray,
  // Any other JSON, sent verbatim as the stored raw snapshot.
  kRawJson,
};

// True when an imported file's parsed content has the shape of one kind.
using ImportContentSniffer = std::function<bool(const QJsonDocument& content)>;

// What Import does with the text it read from the file.
enum class ImportContentHandling : std::uint8_t {
  // Stores it verbatim as the new document's raw snapshot.
  kStoreRawText,
  // Hands it to the editor when the new document opens, because only the editor can parse the
  // format (Markdown into BlockNote blocks).
  kEditorParsesText,
};

// File import/export behaviour of a kind for the native Import/Export actions. A kind without an
// export extension has no file form, which is what hides the Export action for it.
struct DocumentKindFileExchange {
  // Extension without the leading dot suggested when exporting; empty for kinds with no file form.
  std::string export_extension;
  // Lower-case extensions without the leading dot that Import accepts for this kind. Empty when
  // the kind cannot be imported from a file.
  std::vector<std::string> import_extensions;
  // Name filter for the kind's files in file dialogs, e.g. "Jupyter Notebook (*.ipynb)".
  std::string dialog_name_filter;
  // Recognises the kind from the file's content. Content shape wins over file extensions, so a
  // kind with a sniffer claims a matching file whatever the file is called.
  ImportContentSniffer sniff_content;
  // Order in which content sniffers are consulted; lower runs first. Ties go to the kind that was
  // registered first.
  int sniff_order = 0;
  ImportContentHandling import_handling = ImportContentHandling::kStoreRawText;
};

// One entry of a kind's property catalog: a property definition that every new document of the
// kind starts with. A definition is reused across pages, of the same or another kind, only when an
// existing one matches on name, value kind and options; two kinds whose "Status" vocabularies
// differ therefore get two definitions instead of silently sharing whichever was saved first.
struct DocumentKindPropertySpec {
  std::string name;
  knowledge::PropertyValueKind value_kind{knowledge::PropertyValueKind::kText};
  std::vector<std::string> options;
  // Value seeded into the new page's PagePropertyValue. Empty when the value comes from the
  // document being created instead (see defaults_to_creator).
  std::vector<std::string> default_values;
  bool defaults_to_creator = false;
};

// Everything the host needs to know about a document kind beyond the sync, lock and conflict
// machinery, which is identical for every kind. Describes how content is validated, created,
// edited and exchanged with files; it never changes what a record stores for the kind, which is
// the key alone.
struct DocumentKindDescriptor {
  // Stable key, matched case-sensitively and unique per registry.
  std::string key;
  // Human-readable name, shown in the "New document" menu.
  std::string display_name;
  // Whether users create this kind by hand. Kinds that only workflows create, such as a task,
  // are not offered in the menu.
  bool user_creatable = true;
  DocumentKindValidator validator;
  DocumentKindPayload payload = DocumentKindPayload::kRawJson;
  EmptySnapshotFactory make_empty_snapshot;
  DocumentKindFileExchange file_exchange;
  // Qt resource path (":/cppwiki/icons/...") of the kind's icon in the document tree. Empty uses
  // the wiki page icon.
  std::string icon_resource_path;
  std::vector<DocumentKindPropertySpec> property_catalog;
  // Native editor for the kind. Empty means the web editor bundle renders it, routed by key.
  DocumentKindEditorFactory editor_factory;
  // Searchable text of the stored content. Empty when the kind has no extractor yet.
  PlainTextExtractor plain_text;
};

enum class DocumentKindRegistrationError : std::uint8_t {
  kEmptyKey,
  kDuplicateKey,
  kMissingValidator,
  kMissingEmptySnapshot,
};

[[nodiscard]] auto ToString(DocumentKindRegistrationError error) -> std::string_view;

// Maps document kind keys to their descriptors. The default registry (Default()) is the one the
// application handles every document through; a locally constructed registry starts empty, which
// is how tests compose their own kind sets.
//
// Lookups are safe from any thread. Registering, attaching an editor and unregistering run only
// while no other thread is handling documents, at startup and shutdown. A descriptor pointer
// handed out stays valid for as long as the registry lives, even after its kind is unregistered
// or given an editor, so a reader never has to hold the registry's lock.
class DocumentKindRegistry {
 public:
  DocumentKindRegistry();
  DocumentKindRegistry(const DocumentKindRegistry&) = delete;
  auto operator=(const DocumentKindRegistry&) -> DocumentKindRegistry& = delete;
  DocumentKindRegistry(DocumentKindRegistry&&) = delete;
  auto operator=(DocumentKindRegistry&&) -> DocumentKindRegistry& = delete;
  ~DocumentKindRegistry();

  // The process-wide registry, holding the twelve built-in document kinds. It outlives every other
  // static object on purpose: sync threads may still resolve kinds during static destruction.
  [[nodiscard]] static auto Default() -> DocumentKindRegistry&;

  // Adds `descriptor`. On failure the registry is left unchanged.
  auto Register(DocumentKindDescriptor descriptor) -> std::optional<DocumentKindRegistrationError>;

  // Gives `kind` the native editor that `factory` creates. Returns false, changing nothing, when
  // the kind is not registered or already has an editor. This is how a layer above the document
  // model supplies editors for kinds registered without one, such as the built-in project board.
  auto AttachEditorFactory(const DocumentKind& kind, DocumentKindEditorFactory factory) -> bool;

  // Removes a kind. Documents of that kind fall back to the default kind from then on. Returns
  // whether the kind was registered.
  auto Unregister(std::string_view key) -> bool;

  // Descriptor of the kind registered under exactly `key`, or nullptr.
  [[nodiscard]] auto Find(std::string_view key) const -> const DocumentKindDescriptor*;
  [[nodiscard]] auto Find(const DocumentKind& kind) const -> const DocumentKindDescriptor*;

  // Descriptor to handle `kind` with: its own when registered, otherwise the default kind's, so a
  // document never goes unhandled. Nullptr only when even the default kind is not registered.
  // Falling back is logged, once per key.
  [[nodiscard]] auto DescriptorFor(const DocumentKind& kind) const -> const DocumentKindDescriptor*;

  // Resolves a persisted key. An unknown key resolves to the default kind, logged once per key.
  [[nodiscard]] auto FromKey(std::string_view key) const -> DocumentKind;

  // Registered kinds, in registration order.
  [[nodiscard]] auto All() const -> std::vector<const DocumentKindDescriptor*>;

  // Kinds Import accepts files from, in the order Import tries them: content sniffers first, then
  // kinds known by file extension alone.
  [[nodiscard]] auto Importable() const -> std::vector<const DocumentKindDescriptor*>;

 private:
  class Impl;

  std::unique_ptr<Impl> impl_;
};

// Registers the descriptors of the twelve built-in document kinds (see DocumentKind): wikiPage,
// jupyterNotebook, excalidrawCanvas, openApiSpec, projectBoard, task, meeting, markdownPage,
// calendarEvent, clientProfile, colleagueProfile and colleagueGroup. Kinds already present are
// left as they are, so it is safe to call on a registry that has some of them.
void RegisterBuiltInDocumentKinds(DocumentKindRegistry& registry);

}  // namespace cppwiki::document

#endif  // CPPWIKI_SRC_DOCUMENT_DOCUMENT_KIND_REGISTRY_H_
