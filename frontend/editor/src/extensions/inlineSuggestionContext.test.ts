import { Schema } from "prosemirror-model";
import { EditorState } from "prosemirror-state";
import { describe, expect, it } from "vitest";

import { extractInlineContext } from "./inlineSuggestionExtension";

const schema = new Schema({
  nodes: {
    doc: { content: "paragraph+" },
    paragraph: { content: "text*", toDOM: () => ["p", 0], parseDOM: [{ tag: "p" }] },
    text: {},
  },
  marks: {},
});

function stateWithText(text: string): EditorState {
  return EditorState.create({
    doc: schema.node("doc", null, [schema.node("paragraph", null, [schema.text(text)])]),
  });
}

describe("inline suggestion context", () => {
  it("includes text before and after the cursor separated by the cursor marker", () => {
    const state = stateWithText("Hello world");
    // Position 1 is the start of the paragraph's text, so 1 + 5 is after "Hello".
    expect(extractInlineContext(state, 6, 800)).toBe("Hello<CURSOR> world");
  });

  it("bounds both sides of the context", () => {
    const state = stateWithText("abcdefghij");
    expect(extractInlineContext(state, 7, 2)).toBe("ef<CURSOR>gh");
  });

  it("returns empty context for an empty document", () => {
    const state = EditorState.create({
      doc: schema.node("doc", null, [schema.node("paragraph", null, [])]),
    });
    expect(extractInlineContext(state, 1, 800)).toBe("");
  });
});
