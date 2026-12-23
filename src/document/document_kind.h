#ifndef CPPWIKI_SRC_DOCUMENT_DOCUMENT_KIND_H_
#define CPPWIKI_SRC_DOCUMENT_DOCUMENT_KIND_H_

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>

namespace cppwiki::document {

// Stable keys of the twelve built-in document kinds. These are the strings persisted in records and
// sent across the editor bridge, so they must never change. Kinds registered at runtime (ADR-021)
// pick their own keys under the same rule.
inline constexpr std::string_view kWikiPageKey = "wikiPage";
inline constexpr std::string_view kJupyterNotebookKey = "jupyterNotebook";
inline constexpr std::string_view kExcalidrawCanvasKey = "excalidrawCanvas";
inline constexpr std::string_view kOpenApiSpecKey = "openApiSpec";
inline constexpr std::string_view kProjectBoardKey = "projectBoard";
inline constexpr std::string_view kTaskKey = "task";
inline constexpr std::string_view kMeetingKey = "meeting";
inline constexpr std::string_view kMarkdownPageKey = "markdownPage";
inline constexpr std::string_view kCalendarEventKey = "calendarEvent";
inline constexpr std::string_view kClientProfileKey = "clientProfile";
inline constexpr std::string_view kColleagueProfileKey = "colleagueProfile";
inline constexpr std::string_view kColleagueGroupKey = "colleagueGroup";

// The content-schema/renderer discriminator for a Document (ADR-017, ADR-021). All kinds share the
// same sync/lock/conflict machinery (ADR-010/ADR-013) unchanged; what differs is the content shape
// stored in the snapshot and how it is validated and rendered, and all of that is described by the
// kind's DocumentKindDescriptor instead of being compiled in.
//
// A DocumentKind names a kind by its key. The default-constructed value is the wiki page kind,
// which is also what any missing or unregistered key resolves to, so existing documents (which
// predate this field) round-trip as wiki pages unchanged.
//
// The value only borrows its key: a string literal for the constants below, or storage the
// registry interns for everything else. That keeps it cheap to copy and safe in static storage,
// and is why DocumentKindRegistry::FromKey() is the only way to build one from runtime text.
class DocumentKind {
 public:
  constexpr DocumentKind() = default;

  [[nodiscard]] constexpr auto key() const noexcept -> std::string_view {
    return key_;
  }

  friend constexpr auto operator==(const DocumentKind& lhs, const DocumentKind& rhs) noexcept
      -> bool {
    return lhs.key_ == rhs.key_;
  }

  friend constexpr auto operator!=(const DocumentKind& lhs, const DocumentKind& rhs) noexcept
      -> bool {
    return !(lhs == rhs);
  }

  // Declared const and defined inline constexpr below: the class is incomplete inside its
  // own definition, so these cannot carry their initializer here. The inline definitions
  // keep one entity across translation units; MSVC otherwise emits multiple definitions.
  static const DocumentKind kWikiPage;
  static const DocumentKind kJupyterNotebook;
  static const DocumentKind kExcalidrawCanvas;
  static const DocumentKind kOpenApiSpec;
  static const DocumentKind kProjectBoard;
  // Meeting record (issue #249): transcript and metadata captured by the meeting call service.
  static const DocumentKind kMeeting;
  // Read-only imported Markdown page (issue #252): Outline/other connector pages, with source
  // provenance in the snapshot. Created by connectors, never from the New document menu.
  static const DocumentKind kMarkdownPage;
  // Calendar domain (issue #283): local events and contact entities managed by the calendar
  // plugin. Created by the plugin, never from the New document menu.
  static const DocumentKind kCalendarEvent;
  static const DocumentKind kClientProfile;
  static const DocumentKind kColleagueProfile;
  static const DocumentKind kColleagueGroup;
  // Task (Engineering Context Artifact Model Contract, #201): the unit of work handed to an
  // external coding agent. Its content is ordinary BlockNote JSON like kWikiPage — only the `kind`
  // differs, so it can be identified and related (ArtifactRelation) as its own artifact kind.
  // Structured metadata (status, owner) goes through the existing PropertyDefinition/
  // PagePropertyValue records, not a bespoke schema.
  static const DocumentKind kTask;

 private:
  friend class DocumentKindRegistry;

  constexpr explicit DocumentKind(std::string_view key) noexcept : key_(key) {}

  std::string_view key_{kWikiPageKey};
};

inline constexpr DocumentKind DocumentKind::kWikiPage{kWikiPageKey};
inline constexpr DocumentKind DocumentKind::kJupyterNotebook{kJupyterNotebookKey};
inline constexpr DocumentKind DocumentKind::kExcalidrawCanvas{kExcalidrawCanvasKey};
inline constexpr DocumentKind DocumentKind::kOpenApiSpec{kOpenApiSpecKey};
inline constexpr DocumentKind DocumentKind::kProjectBoard{kProjectBoardKey};
inline constexpr DocumentKind DocumentKind::kTask{kTaskKey};
inline constexpr DocumentKind DocumentKind::kMeeting{kMeetingKey};
inline constexpr DocumentKind DocumentKind::kMarkdownPage{kMarkdownPageKey};
inline constexpr DocumentKind DocumentKind::kCalendarEvent{kCalendarEventKey};
inline constexpr DocumentKind DocumentKind::kClientProfile{kClientProfileKey};
inline constexpr DocumentKind DocumentKind::kColleagueProfile{kColleagueProfileKey};
inline constexpr DocumentKind DocumentKind::kColleagueGroup{kColleagueGroupKey};

// Persistence key for a given kind. This is the value stored in records and sent across the editor
// bridge, not a numeric id, so on-disk records stay stable no matter which kinds are registered
// (same convention as AccentColor's ToAccentColorKey).
[[nodiscard]] inline auto ToDocumentKindKey(const DocumentKind& kind) -> std::string {
  return std::string(kind.key());
}

// Inverse of ToDocumentKindKey(): resolves `key` in the default DocumentKindRegistry. Unknown,
// empty or missing keys (e.g. records written before this field existed) fall back to
// DocumentKind::kWikiPage, so existing documents round-trip as wiki pages unchanged. The fallback
// is logged, once per unknown key.
[[nodiscard]] auto DocumentKindFromKey(const std::string& key) -> DocumentKind;

}  // namespace cppwiki::document

template <>
struct std::hash<cppwiki::document::DocumentKind> {
  [[nodiscard]] auto operator()(const cppwiki::document::DocumentKind& kind) const noexcept
      -> std::size_t {
    return std::hash<std::string_view>{}(kind.key());
  }
};

#endif  // CPPWIKI_SRC_DOCUMENT_DOCUMENT_KIND_H_
