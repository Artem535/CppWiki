import { encryptAttachment } from "matrix-encrypt-attachment";
import { EventType, type MatrixClient, type Room } from "matrix-js-sdk";

export type AttachmentKind = "file" | "image" | "audio";

export type SendAttachmentOptions = {
  kind?: AttachmentKind;
  filename?: string;
  mimetype?: string;
  body?: string;
  durationMs?: number;
};

// Uploads a plain or encrypted Matrix attachment. Encrypted rooms use the v2 AES-CTR
// attachment protocol; the ciphertext is uploaded without a filename to avoid leaking it,
// and the event carries the key/iv/hash metadata instead of a plain URL.
export async function sendMatrixAttachment(
  client: MatrixClient,
  room: Room,
  file: Blob,
  options: SendAttachmentOptions = {},
): Promise<void> {
  const filename = options.filename ?? (file as Blob & { name?: string }).name ?? "attachment";
  const mimetype = options.mimetype ?? (file.type || "application/octet-stream");
  const kind =
    options.kind ?? (mimetype.startsWith("image/") ? "image" : "file");
  const msgtype = kind === "image" ? "m.image" : kind === "audio" ? "m.audio" : "m.file";
  const body = options.body ?? filename;
  const info = {
    mimetype,
    size: file.size,
    ...(options.durationMs !== undefined ? { duration: options.durationMs } : {}),
  };

  if (client.isRoomEncrypted(room.roomId)) {
    const encrypted = await encryptAttachment(await file.arrayBuffer());
    const upload = await client.uploadContent(
      new Blob([encrypted.data], { type: "application/octet-stream" }),
      { type: "application/octet-stream", includeFilename: false },
    );
    await client.sendEvent(room.roomId, EventType.RoomMessage, {
      msgtype,
      body,
      filename,
      info,
      file: { ...encrypted.info, url: upload.content_uri },
    } as never);
    return;
  }

  const upload = await client.uploadContent(file, { name: filename, type: mimetype });
  await client.sendEvent(room.roomId, EventType.RoomMessage, {
    msgtype,
    body,
    filename,
    info,
    url: upload.content_uri,
  } as never);
}
