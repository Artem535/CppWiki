import { describe, expect, it, vi } from "vitest";

import type { EditorBridge } from "../bridge/editorBridge";
import { getClipboardFiles, resolveClipboardPaste } from "./clipboardAttachments";

function clipboardEventWithItems(items: DataTransferItem[]): ClipboardEvent {
  return { clipboardData: { items } } as unknown as ClipboardEvent;
}

function clipboardEventWithFiles(files: File[]): ClipboardEvent {
  return { clipboardData: { files } } as unknown as ClipboardEvent;
}

describe("clipboard attachment extraction", () => {
  it("extracts clipboard files and gives unnamed images a stable filename", () => {
    const image = new File([new Uint8Array([1, 2, 3])], "", { type: "image/png" });
    const item = {
      kind: "file",
      getAsFile: () => image,
    } as unknown as DataTransferItem;

    const files = getClipboardFiles(clipboardEventWithItems([item]));

    expect(files).toHaveLength(1);
    expect(files[0].name).toBe("clipboard-1.png");
    expect(files[0].type).toBe("image/png");
  });

  it("ignores text clipboard items", () => {
    const item = {
      kind: "string",
      getAsFile: () => null,
    } as unknown as DataTransferItem;

    expect(getClipboardFiles(clipboardEventWithItems([item]))).toEqual([]);
  });

  it("ignores file items that cannot provide a File", () => {
    const item = {
      kind: "file",
      getAsFile: () => null,
    } as unknown as DataTransferItem;

    expect(getClipboardFiles(clipboardEventWithItems([item]))).toEqual([]);
  });

  it("also extracts files exposed through the clipboard file list", () => {
    const file = new File([new Uint8Array([1])], "notes.txt", { type: "text/plain" });

    expect(getClipboardFiles(clipboardEventWithFiles([file]))).toEqual([file]);
  });

  it("dedupes the same clipboard file exposed as two distinct File objects", () => {
    const fromItem = new File([new Uint8Array([1, 2, 3])], "image.png", {
      type: "image/png",
      lastModified: 0,
    });
    const fromList = new File([new Uint8Array([1, 2, 3])], "image.png", {
      type: "image/png",
      lastModified: 1000,
    });
    const item = { kind: "file", getAsFile: () => fromItem } as unknown as DataTransferItem;
    const event = {
      clipboardData: { items: [item], files: [fromList] },
    } as unknown as ClipboardEvent;

    expect(getClipboardFiles(event)).toHaveLength(1);
  });

  it("keeps distinct files that differ in size even with the same name", () => {
    const small = new File([new Uint8Array([1])], "image.png", { type: "image/png" });
    const large = new File([new Uint8Array([1, 2, 3])], "image.png", { type: "image/png" });
    const item = { kind: "file", getAsFile: () => small } as unknown as DataTransferItem;
    const event = {
      clipboardData: { items: [item], files: [large] },
    } as unknown as ClipboardEvent;

    expect(getClipboardFiles(event)).toHaveLength(2);
  });
});

describe("clipboard paste resolution", () => {
  it("probes the native bridge when the paste event has no clipboardData", async () => {
    const pasted = {
      attachmentId: "attachment-1",
      uri: "cppwiki-attachment://attachment-1",
      filename: "clipboard.png",
      mimeType: "image/png",
      sizeBytes: 3,
    };
    const pasteClipboardAttachment = vi.fn(async () => ({
      apiVersion: 1 as const,
      ok: true as const,
      result: pasted,
    }));
    const bridge = { pasteClipboardAttachment } as unknown as EditorBridge;
    const upload = vi.fn();

    const result = await resolveClipboardPaste(
      { clipboardData: undefined } as unknown as Pick<ClipboardEvent, "clipboardData">,
      bridge,
      upload,
    );

    expect(pasteClipboardAttachment).toHaveBeenCalledTimes(1);
    expect(upload).not.toHaveBeenCalled();
    expect(result).toEqual([pasted]);
  });

  it("returns no attachments and no error when the clipboard has no attachment", async () => {
    const bridge = {
      pasteClipboardAttachment: vi.fn(async () => ({
        apiVersion: 1 as const,
        ok: false as const,
        error: { code: "clipboard_unsupported", message: "no image" },
      })),
    } as unknown as EditorBridge;

    const reportError = vi.fn();
    const result = await resolveClipboardPaste(
      { clipboardData: undefined } as unknown as Pick<ClipboardEvent, "clipboardData">,
      bridge,
      vi.fn(),
      reportError,
    );

    expect(result).toEqual([]);
    expect(reportError).not.toHaveBeenCalled();
  });

  it("uploads files exposed by the paste event through the upload function", async () => {
    const image = new File([new Uint8Array([1, 2, 3])], "shot.png", { type: "image/png" });
    const item = { kind: "file", getAsFile: () => image } as unknown as DataTransferItem;
    const bridge = {
      pasteClipboardAttachment: vi.fn(),
    } as unknown as EditorBridge;
    const upload = vi.fn(async () => ({
      apiVersion: 1 as const,
      ok: true as const,
      result: { attachmentId: "attachment-2", uri: "cppwiki-attachment://attachment-2" },
    }));

    const result = await resolveClipboardPaste(
      clipboardEventWithItems([item]),
      bridge,
      upload,
    );

    expect(bridge.pasteClipboardAttachment).not.toHaveBeenCalled();
    expect(upload).toHaveBeenCalledWith(bridge, image);
    expect(result).toEqual([
      {
        attachmentId: "attachment-2",
        uri: "cppwiki-attachment://attachment-2",
        filename: "shot.png",
        mimeType: "image/png",
        sizeBytes: 3,
      },
    ]);
  });
});
