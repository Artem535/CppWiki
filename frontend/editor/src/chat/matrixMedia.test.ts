import { afterEach, describe, expect, it, vi } from "vitest";
import { encryptAttachment } from "matrix-encrypt-attachment";
import type { MatrixClient } from "matrix-js-sdk";

import { loadMatrixMediaBlob } from "./matrixMedia";

function fakeClient(): MatrixClient {
  return {
    getAccessToken: () => "test-token",
  } as unknown as MatrixClient;
}

afterEach(() => {
  vi.unstubAllGlobals();
});

describe("Matrix media download", () => {
  it("fetches authenticated unencrypted media with a bearer token", async () => {
    const fetchMock = vi.fn(async () => new Response("plain voice bytes", { status: 200 }));
    vi.stubGlobal("fetch", fetchMock);

    const blob = await loadMatrixMediaBlob(fakeClient(), {
      sourceUrl: "https://matrix.example/_matrix/client/v1/media/download/example/id",
      encrypted: false,
      mimetype: "text/plain",
    });

    expect(await blob.text()).toBe("plain voice bytes");
    expect(fetchMock).toHaveBeenCalledWith(
      "https://matrix.example/_matrix/client/v1/media/download/example/id",
      { headers: { Authorization: "Bearer test-token" } },
    );
  });

  it("decrypts v2 Matrix attachments after download", async () => {
    const plaintext = new TextEncoder().encode("secret voice bytes");
    const encrypted = await encryptAttachment(plaintext.buffer as ArrayBuffer);
    const fetchMock = vi.fn(async () => new Response(encrypted.data, { status: 200 }));
    vi.stubGlobal("fetch", fetchMock);

    const blob = await loadMatrixMediaBlob(fakeClient(), {
      sourceUrl: "https://matrix.example/_matrix/client/v1/media/download/example/encrypted",
      encrypted: true,
      encryptedFile: encrypted.info,
      mimetype: "audio/ogg",
    });

    expect(blob.type).toBe("audio/ogg");
    expect(await blob.text()).toBe("secret voice bytes");
  });
});
