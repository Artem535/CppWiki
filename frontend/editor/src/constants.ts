export const snapshotDebounceMs = 500;

// Inline ghost-text suggestions (issue #59). The debounce is deliberately
// longer than the original 450ms: at that pace the ghost text popped up while
// the user was still composing and interfered with editing. A ~1.2s pause reads
// as "waiting for a suggestion" without competing with typing.
export const inlineSuggestionDebounceMs = 1200;
// Caps how much text is sent on EACH side of the cursor (local context only,
// not the whole document), keeping prompts bounded for slower providers.
export const inlineSuggestionContextChars = 800;
// Placed between the text before and after the cursor in inline-completion
// requests; kAiSystemPromptInline in core/constants.h explains this marker.
export const inlineCursorMarker = "<CURSOR>";

// Mermaid diagram block (ADR-017, issue #50): how long to wait after the last keystroke in a
// diagram's source before re-rendering it — mermaid.render() does real layout work, so
// re-running it on every keystroke would be wasteful and janky while typing.
export const mermaidRenderDebounceMs = 400;

export const mockPageId = "mock-page";
export const mockHeadingBlockId = "mock-heading";
export const mockBodyBlockId = "mock-body";
export const mockPageTitle = "Welcome to CppWiki";
export const mockHeadingText = "CppWiki";
export const mockBodyText = "Running without Qt bridge.";
export const mockPageCreatedAt = "2026-06-16T00:00:00.000Z";
export const mockPageUpdatedAt = "2026-06-16T00:00:00.000Z";

export const emptyStateTitle = "Select a page";
export const emptyStateMessage =
  "Choose a document from the page list. The editor will open it here and save changes automatically while you write.";
