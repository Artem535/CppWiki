#ifndef CPPWIKI_SRC_DOCUMENT_MARKDOWN_PAGE_SCHEMA_H_
#define CPPWIKI_SRC_DOCUMENT_MARKDOWN_PAGE_SCHEMA_H_

#include <QByteArray>
#include <string>
#include <string_view>

#include "document/document_validator.h"

namespace cppwiki::document {

// Typed provenance properties carried by every imported Markdown page (see the kind descriptor).
// Values are written by the connector through the platform DocumentAccess facade; the snapshot
// carries the same provenance so a page can also be rebuilt from its own content.
inline constexpr std::string_view kMarkdownPageSourceSystemProperty = "Source system";
inline constexpr std::string_view kMarkdownPageSourceUrlProperty = "Source URL";
inline constexpr std::string_view kMarkdownPageSourceCollectionProperty = "Source collection";
inline constexpr std::string_view kMarkdownPageSourceDocumentProperty = "Source page id";
inline constexpr std::string_view kMarkdownPageSourceRevisionProperty = "Source revision";
inline constexpr std::string_view kMarkdownPageSourceUpdatedAtProperty = "Source updated at";

// Provenance of an imported Markdown page. The connector owns the values; the page kind stores
// them in the snapshot so imported documents can be traced and re-synced without a side index.
struct MarkdownPageSource {
  std::string system;
  std::string base_url;
  std::string collection_id;
  std::string collection_name;
  std::string document_id;
  std::string url;
  std::string revision;
  std::string updated_at;
};

struct MarkdownPageDocument {
  std::string title;
  std::string markdown;
  MarkdownPageSource source;
};

// Snapshot schema for the read-only markdownPage kind:
// {"schema_version":1,"title":"...","markdown":"...","source":{...}}.
[[nodiscard]] auto SerializeMarkdownPageDocument(const MarkdownPageDocument& document)
    -> QByteArray;
[[nodiscard]] auto ParseMarkdownPageDocument(std::string_view snapshot_json,
                                             MarkdownPageDocument* document, std::string* error)
    -> bool;
[[nodiscard]] auto ValidateMarkdownPageSnapshotJson(const QByteArray& snapshot_json)
    -> DocumentValidator::Result;
[[nodiscard]] auto MakeEmptyMarkdownPageSnapshot(std::string_view document_id,
                                                 std::string_view title) -> QByteArray;

// Plain-text body for search: the Markdown text itself (the host prefixes the title).
[[nodiscard]] auto MarkdownPagePlainTextFromSnapshot(const QByteArray& snapshot_json)
    -> std::string;

}  // namespace cppwiki::document

#endif  // CPPWIKI_SRC_DOCUMENT_MARKDOWN_PAGE_SCHEMA_H_
