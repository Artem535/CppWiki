#ifndef CPPWIKI_SRC_DOCUMENT_DOCUMENT_H_
#define CPPWIKI_SRC_DOCUMENT_DOCUMENT_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "document/document_kind.h"

namespace cppwiki::document {

enum class SchemaVersion : std::int32_t { kV1 = 1 };

enum class BlockType : std::uint8_t {
  kParagraph,
  kHeading,
  kBulletListItem,
  kNumberedListItem,
  kCheckListItem,
  kQuote,
  kToggleListItem,
  kCodeBlock,
  kTable,
  kImage,
  kVideo,
  kAudio,
  kFile,
  kDivider,
  kPageBreak,
  // Mermaid diagram block (ADR-017, issue #50): a custom BlockNote block spec whose inline
  // content is the raw Mermaid diagram source text, rendered to SVG client-side in
  // frontend/editor — this validator only needs to recognize the block type name and extract
  // the source text like any other inline-content block, not understand Mermaid syntax itself.
  kMermaid,
  // Synchronized attachment block (issue #148): the persisted BlockNote props contain the
  // opaque attachment id/URI and display metadata; bytes live in the repository, not snapshot.
  kAttachment,
};

struct HeadingProps {
  std::int8_t level{};
};

struct Block {
  std::string id;
  BlockType type{};
  std::string text_content;
  std::optional<HeadingProps> heading_props;
  std::optional<bool> checked;
  std::vector<Block> children;
};

struct PageMetadata {
  std::string id;
  SchemaVersion schema_version{SchemaVersion::kV1};
  DocumentKind kind{DocumentKind::kWikiPage};
  std::string title;
  std::string workspace_id;
  std::optional<std::string> parent_id;
  std::int32_t sort_order{};
  std::string created_at;
  std::string updated_at;
  std::string created_by;
  std::string updated_by;
  std::int64_t content_version{1};
  // Issue #165: soft-delete state. nullopt means the page is live; set to the UTC timestamp of
  // the trash action means it's in the trash (still on disk/in storage, hidden from the normal
  // document tree) until restored (cleared back to nullopt) or permanently deleted.
  std::optional<std::string> trashed_at;
};

struct Document {
  PageMetadata metadata;
  std::vector<Block> blocks;
};

}  // namespace cppwiki::document

#endif  // CPPWIKI_SRC_DOCUMENT_DOCUMENT_H_
