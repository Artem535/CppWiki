import {
  decryptAttachment,
  type IEncryptedFile,
} from "matrix-encrypt-attachment";
import type { MatrixClient } from "matrix-js-sdk";

export type EncryptedAttachment = IEncryptedFile & {
  url?: string;
};

export type MatrixMediaTarget = {
  sourceUrl: string | null;
  encrypted: boolean;
  encryptedFile?: EncryptedAttachment;
  mimetype?: string;
};

// Matrix's authenticated media endpoint expects a bearer token; browser <img>/<audio>
// elements cannot attach one, so both plain and encrypted attachments are fetched here.
// Encrypted files additionally use the v1/v2 AES-CTR attachment protocol.
export async function loadMatrixMediaBlob(
  client: MatrixClient,
  media: MatrixMediaTarget,
): Promise<Blob> {
  const token = client.getAccessToken();
  if (!token) {
    throw new Error("The Matrix session is not authenticated.");
  }
  if (!media.sourceUrl) {
    throw new Error("This attachment has no downloadable media URL.");
  }

  const response = await fetch(media.sourceUrl, {
    headers: { Authorization: `Bearer ${token}` },
  });
  if (!response.ok) {
    throw new Error(`Media download failed (${response.status}).`);
  }

  if (media.encrypted) {
    if (!media.encryptedFile) {
      throw new Error("The encrypted attachment metadata is missing.");
    }
    const ciphertext = await response.arrayBuffer();
    const plaintext = await decryptAttachment(ciphertext, media.encryptedFile);
    return new Blob([plaintext], { type: media.mimetype ?? "application/octet-stream" });
  }

  return response.blob();
}

export async function loadMatrixMediaObjectUrl(
  client: MatrixClient,
  media: MatrixMediaTarget,
): Promise<string> {
  const blob = await loadMatrixMediaBlob(client, media);
  return URL.createObjectURL(blob);
}
