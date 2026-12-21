import { describe, expect, it } from "vitest";
import { EventType, type MatrixClient, type MatrixEvent, type Room, type Thread } from "matrix-js-sdk";

import {
  collectMessages,
  collectReactions,
  formatBytes,
  formatDuration,
  threadReplyEvents,
  type ThreadParticipant,
} from "./chatModel";

type FakeEventOptions = {
  id: string;
  type?: string;
  sender?: string;
  ts?: number;
  content: Record<string, unknown>;
  redacted?: boolean;
};

function fakeEvent({
  id,
  type = "m.room.message",
  sender = "@alice:example.com",
  ts = 1_700_000_000_000,
  content,
  redacted = false,
}: FakeEventOptions): MatrixEvent {
  return {
    getId: () => id,
    getType: () => type,
    getSender: () => sender,
    getTs: () => ts,
    getContent: <T,>() => content as T,
    isRedacted: () => redacted,
  } as unknown as MatrixEvent;
}

function fakeRoom(names: Record<string, string>): Room {
  return {
    getMember: (userId: string) =>
      userId in names ? ({ name: names[userId] } as unknown as ReturnType<Room["getMember"]>) : null,
  } as unknown as Room;
}

function fakeClient(): MatrixClient {
  return {
    mxcUrlToHttp: (url: string) => `${url}?auth=1`,
  } as unknown as MatrixClient;
}

describe("chat model threads", () => {
  const root = fakeEvent({ id: "$root", content: { body: "root", msgtype: "m.text" } });
  const reply = fakeEvent({
    id: "$reply",
    sender: "@bob:example.com",
    ts: 1_700_000_060_000,
    content: { body: "reply", msgtype: "m.text" },
  });
  const thread = {
    id: "$root",
    rootEvent: root,
    events: [root, reply],
  } as unknown as Thread;

  it("counts thread messages separately from the root", () => {
    expect(threadReplyEvents(thread).map((event) => event.getId())).toEqual(["$reply"]);
  });

  it("attaches thread metadata to the main message", () => {
    const messages = collectMessages(
      fakeRoom({ "@bob:example.com": "Bob" }),
      [root, reply],
      fakeClient(),
      "@me:example.com",
      new Map(),
      new Map([["$root", thread]]),
    );

    expect(messages).toHaveLength(2);
    const main = messages.find((message) => message.id === "$root");
    const participant = main?.threadParticipants[0] as ThreadParticipant;
    expect(main).toMatchObject({
      threadCount: 1,
      threadId: "$root",
      threadLastTs: 1_700_000_060_000,
    });
    expect(participant).toMatchObject({ name: "Bob", initials: "B" });
  });
});

describe("chat model reactions", () => {
  it("aggregates annotations and marks the current user's reaction", () => {
    const events = [
      fakeEvent({
        id: "$own",
        type: EventType.Reaction,
        sender: "@me:example.com",
        content: {
          "m.relates_to": { rel_type: "m.annotation", event_id: "$target", key: "👍" },
        },
      }),
      fakeEvent({
        id: "$other",
        type: EventType.Reaction,
        sender: "@alice:example.com",
        content: {
          "m.relates_to": { rel_type: "m.annotation", event_id: "$target", key: "👍" },
        },
      }),
      fakeEvent({
        id: "$redacted",
        type: EventType.Reaction,
        sender: "@me:example.com",
        redacted: true,
        content: {
          "m.relates_to": { rel_type: "m.annotation", event_id: "$target", key: "🎉" },
        },
      }),
      fakeEvent({
        id: "$different-key",
        type: EventType.Reaction,
        sender: "@alice:example.com",
        content: {
          "m.relates_to": { rel_type: "m.annotation", event_id: "$target", key: "🎉" },
        },
      }),
    ];

    const reactions = collectReactions(events, "@me:example.com").get("$target") ?? [];

    expect(reactions).toEqual([
      { key: "👍", count: 2, active: true, eventId: "$own" },
      { key: "🎉", count: 1, active: false },
    ]);
  });
});

describe("chat model attachments", () => {
  it("resolves unencrypted media URLs through the Matrix client", () => {
    const file = fakeEvent({
      id: "$file",
      content: {
        body: "spec.pdf",
        msgtype: "m.file",
        url: "mxc://example.com/spec",
        filename: "spec.pdf",
        info: { mimetype: "application/pdf", size: 2048 },
      },
    });

    const messages = collectMessages(
      fakeRoom({}),
      [file],
      fakeClient(),
      "@me:example.com",
      new Map(),
      new Map(),
    );

    expect(messages[0].attachment).toEqual({
      kind: "file",
      filename: "spec.pdf",
      size: 2048,
      durationMs: undefined,
      mimetype: "application/pdf",
      sourceUrl: "mxc://example.com/spec?auth=1",
      encrypted: false,
    });
  });

  it("keeps the encrypted attachment metadata for the browser decryptor", () => {
    const file = fakeEvent({
      id: "$encrypted",
      content: {
        body: "voice.ogg",
        msgtype: "m.audio",
        file: {
          url: "mxc://example.com/encrypted",
          key: {
            kty: "oct",
            alg: "A256CTR",
            ext: true,
            key_ops: ["encrypt", "decrypt"],
            k: "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA",
          },
          iv: "AAAAAAAAAAAAAAAAAAAAAA",
          hashes: { sha256: "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA" },
          v: "v2",
        },
        filename: "voice.ogg",
        info: { mimetype: "audio/ogg", duration: 12_000 },
      },
    });

    const messages = collectMessages(
      fakeRoom({}),
      [file],
      fakeClient(),
      "@me:example.com",
      new Map(),
      new Map(),
    );

    expect(messages[0].attachment).toMatchObject({
      kind: "audio",
      filename: "voice.ogg",
      durationMs: 12_000,
      sourceUrl: "mxc://example.com/encrypted?auth=1",
      encrypted: true,
    });
  });
});

describe("chat model formatting", () => {
  it("formats durations and byte sizes for attachment cards", () => {
    expect(formatDuration(12_000)).toBe("0:12");
    expect(formatBytes(2048)).toBe("2.0 KB");
  });
});
