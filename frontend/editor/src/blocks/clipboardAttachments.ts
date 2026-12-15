import type { BridgeResult, EditorBridge, StoredAttachment } from "../bridge/editorBridge";

/**
 * Returns files exposed by a browser clipboard event.
 *
 * Clipboard images are represented as DataTransferItems rather than as a normal file list
 * in Chromium/QWebEngine, so reading `clipboardData.files` alone misses them.
 */
export function getClipboardFiles(event: ClipboardEvent): File[] {
  const clipboardData = event.clipboardData;
  if (!clipboardData) {
    return [];
  }

  const filesFromItems = Array.from(clipboardData.items ?? [])
    .filter((item) => item.kind === "file")
    .map((item) => item.getAsFile())
    .filter((file): file is File => file !== null);
  const filesFromList = Array.from(clipboardData.files ?? []);

  // Some clipboard providers expose the same file through both items and files. Keep the
  // insertion deterministic and avoid creating duplicate attachment blocks. Chromium/QWebEngine
  // can return two distinct File objects for that same file with different lastModified
  // timestamps, so the files list is matched against the items list by name/type/size rather
  // than by object identity.
  const uniqueFiles = [...filesFromItems];
  for (const file of filesFromList) {
    const duplicate = filesFromItems.some(
      (itemFile) =>
        itemFile.name === file.name && itemFile.type === file.type && itemFile.size === file.size,
    );
    if (!duplicate) {
      uniqueFiles.push(file);
    }
  }

  return uniqueFiles.map((file, index) => ensureClipboardFileName(file, index));
}

function ensureClipboardFileName(file: File, index: number): File {
  if (file.name) {
    return file;
  }

  const extension = file.type.includes("/") ? file.type.split("/")[1] : "bin";
  return new File([file], `clipboard-${index + 1}.${extension}`, {
    lastModified: file.lastModified,
    type: file.type || "application/octet-stream",
  });
}

export type ClipboardAttachment = StoredAttachment & {
  filename: string;
  mimeType: string;
  sizeBytes: number;
};

/**
 * Resolves a paste event into attachments. When the event exposes no files (some
 * providers/QWebEngine configurations only put the image on the native clipboard), the native
 * bridge is probed instead. Text/HTML pastes must be routed to BlockNote's default handler
 * synchronously by the caller, since `clipboardData` is only readable during event dispatch.
 */
export async function resolveClipboardPaste(
  event: Pick<ClipboardEvent, "clipboardData">,
  bridge: EditorBridge,
  upload: (bridge: EditorBridge, file: File) => Promise<BridgeResult<StoredAttachment>>,
  reportError: (message: string, detail: unknown) => void = (message, detail) =>
    console.error(message, detail),
): Promise<ClipboardAttachment[]> {
  const files = getClipboardFiles(event as ClipboardEvent);
  if (files.length === 0) {
    const pasted = await bridge.pasteClipboardAttachment();
    if (pasted.ok) {
      return [{ ...pasted.result }];
    }
    if (pasted.error.code !== "clipboard_unsupported" && pasted.error.code !== "clipboard_empty") {
      reportError("Failed to read clipboard attachment", pasted.error);
    }
    return [];
  }

  const attachments: ClipboardAttachment[] = [];
  for (const file of files) {
    const uploaded = await upload(bridge, file);
    if (!uploaded.ok) {
      reportError("Failed to upload clipboard attachment", uploaded.error);
      continue;
    }
    attachments.push({
      ...uploaded.result,
      filename: file.name,
      mimeType: file.type || "application/octet-stream",
      sizeBytes: file.size,
    });
  }
  return attachments;
}
