#ifndef CPPWIKI_SRC_DOCUMENT_DOCUMENT_VALIDATOR_H_
#define CPPWIKI_SRC_DOCUMENT_DOCUMENT_VALIDATOR_H_

#include <QByteArray>
#include <cstdint>
#include <optional>
#include <string>

#include "document/block_note_snapshot.h"
#include "document/document.h"

namespace cppwiki::document {

enum class ValidationErrorCode : std::uint8_t {
  kInvalidJson,
  kInvalidRoot,
  kMissingSchemaVersion,
  // Issue #163: schema_version is present but this app build doesn't recognize it (e.g. a
  // document written by a newer CppWiki version) -- distinct from kMissingSchemaVersion so
  // callers/UI can tell "invalid document" apart from "needs an app upgrade to open."
  kUnsupportedSchemaVersion,
  kMissingPageId,
  kMissingBlockId,
  kEmptyBlockId,
  kDuplicateBlockId,
  kUnsupportedBlockType,
  kInvalidHeadingLevel,
  kInvalidChildren,
  // Meeting record payload (issue #249): the meeting metadata or transcript does not match the
  // documented shape.
  kInvalidMeetingMetadata,
  kInvalidTranscriptPhrase,
  kInvalidSummary,
  kInvalidMarkdownPage,
  kInvalidCalendarDocument,
};

[[nodiscard]] auto ToString(ValidationErrorCode code) -> std::string;

struct ValidationError {
  ValidationErrorCode code;
  std::string message;
};

class DocumentValidator {
 public:
  struct Result {
    std::optional<Document> document;
    std::optional<BlockNoteDocumentSnapshot> snapshot;
    std::string raw_snapshot_json;
    std::optional<ValidationError> error;
  };

  // The two validation strategies the built-in kinds use. A kind's descriptor names one of them
  // or brings its own (see DocumentKindDescriptor::validator).
  //
  // BlockNote JSON (wiki page, task): validates the snapshot as a BlockNote document or block
  // array, exactly as the wiki page always has.
  [[nodiscard]] static Result ValidateBlockNoteSnapshot(const QByteArray& snapshot_json);

  // Any other JSON (nbformat, Excalidraw, ...): full schema validation is out of scope here (see
  // #52/#53), so this only checks the payload is well-formed JSON. Callers get a real
  // ValidationError instead of silently accepting garbage, without this validator having to know
  // the nbformat/Excalidraw schemas. `document` and `snapshot` are left unset since neither
  // Document nor BlockNoteDocumentSnapshot applies to such content.
  [[nodiscard]] static Result ValidateWellFormedJsonSnapshot(const QByteArray& snapshot_json);

  // Validates `snapshot_json` with the validator of `kind`, as registered in the default
  // DocumentKindRegistry.
  [[nodiscard]] static Result ParseAndValidateSnapshot(const QByteArray& snapshot_json,
                                                       DocumentKind kind = DocumentKind::kWikiPage);
};

}  // namespace cppwiki::document

#endif  // CPPWIKI_SRC_DOCUMENT_DOCUMENT_VALIDATOR_H_
