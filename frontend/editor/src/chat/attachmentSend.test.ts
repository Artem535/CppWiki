import { describe, expect, it, vi } from "vitest";
import { EventType, type MatrixClient, type Room } from "matrix-js-sdk";

import { sendMatrixAttachment } from "./attachmentSend";

function fakeClient(encrypted: boolean) {
  const uploadContent = vi.fn(async (_file: Blob, _opts?: unknown) => ({
    content_uri: "mxc://example.com/uploaded",
  }));
  const sendEvent = vi.fn(async (_roomId: string, _type: string, _content: unknown) => ({
    event_id: "$event",
  }));
  return {
    client: {
      isRoomEncrypted: () => encrypted,
      uploadContent,
      sendEvent,
    } as unknown as MatrixClient,
    uploadContent,
    sendEvent,
  };
}

const room = { roomId: "!room:example.com" } as unknown as Room;

describe("Matrix attachment sending", () => {
  it("uploads a plain file and sends an m.file event", async () => {
    const { client, uploadContent, sendEvent } = fakeClient(false);
    const file = new Blob(["hello"], { type: "text/plain" });

    await sendMatrixAttachment(client, room, file, { filename: "hello.txt" });

    expect(uploadContent).toHaveBeenCalledWith(file, { name: "hello.txt", type: "text/plain" });
    expect(sendEvent).toHaveBeenCalledWith(
      room.roomId,
      EventType.RoomMessage,
      expect.objectContaining({
        msgtype: "m.file",
        body: "hello.txt",
        filename: "hello.txt",
        url: "mxc://example.com/uploaded",
        info: expect.objectContaining({ mimetype: "text/plain", size: 5 }),
      }),
    );
  });

  it("encrypts and uploads ciphertext in an encrypted room", async () => {
    const { client, uploadContent, sendEvent } = fakeClient(true);
    const file = new Blob(["secret voice"], { type: "audio/ogg" });

    await sendMatrixAttachment(client, room, file, {
      kind: "audio",
      filename: "voice.ogg",
      body: "Voice message",
      durationMs: 2300,
    });

    const uploadedBlob = uploadContent.mock.calls[0][0] as Blob;
    expect(uploadContent).toHaveBeenCalledWith(uploadedBlob, {
      type: "application/octet-stream",
      includeFilename: false,
    });
    const content = sendEvent.mock.calls[0][2] as {
      msgtype: string;
      body: string;
      filename: string;
      url?: string;
      info: { duration?: number };
      file: { url: string; key: unknown; iv: string; hashes: { sha256: string }; v: string };
    };
    expect(content.msgtype).toBe("m.audio");
    expect(content.body).toBe("Voice message");
    expect(content.info.duration).toBe(2300);
    expect(content.url).toBeUndefined();
    expect(content.file.url).toBe("mxc://example.com/uploaded");
    expect(content.file.v).toBe("v2");
    expect(content.file.key).toBeTruthy();
    expect(content.file.iv).toBeTruthy();
    expect(content.file.hashes.sha256).toBeTruthy();
  });
});
