#ifndef CPPWIKI_SRC_DOCUMENT_DOCUMENT_PLAIN_TEXT_H_
#define CPPWIKI_SRC_DOCUMENT_DOCUMENT_PLAIN_TEXT_H_

#include <QByteArray>
#include <string>

namespace cppwiki::document {

struct BlockNoteDocumentSnapshot;

// Plain-text extraction for BlockNote-backed kinds (wiki page, task). Mirrors the context-pack
// walker: paragraph/heading/list-item/checkbox inline text, nested children flattened in
// document order, no inline marks or formatting.
[[nodiscard]] auto BlockNotePlainText(const BlockNoteDocumentSnapshot& snapshot) -> std::string;
[[nodiscard]] auto BlockNotePlainTextFromSnapshot(const QByteArray& snapshot_json) -> std::string;

// Fallback extraction for JSON-shaped kinds: every string value in document order, joined by
// newlines. Keys are metadata, not body text.
[[nodiscard]] auto JsonPlainTextFromSnapshot(const QByteArray& snapshot_json) -> std::string;

}  // namespace cppwiki::document

#endif  // CPPWIKI_SRC_DOCUMENT_DOCUMENT_PLAIN_TEXT_H_
