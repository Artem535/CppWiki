import {
  EventType,
  RelationType,
  type MatrixClient,
  type MatrixEvent,
  type Room,
  type Thread,
} from "matrix-js-sdk";
import type { EncryptedAttachment } from "./matrixMedia";

const AVATAR_COLORS = ["#4c9d7a", "#d06565", "#9b6bd6", "#b274c9", "#4f7cff", "#c58b4a"];

export type ReactionView = {
  key: string;
  count: number;
  active: boolean;
  eventId?: string;
};

export type AttachmentView = {
  kind: "file" | "image" | "audio";
  filename: string;
  size?: number;
  durationMs?: number;
  mimetype?: string;
  sourceUrl: string | null;
  encrypted: boolean;
  encryptedFile?: EncryptedAttachment;
};

export type ThreadParticipant = {
  name: string;
  initials: string;
  color: string;
};

export type MessageView = {
  id: string;
  senderId: string;
  senderName: string;
  initials: string;
  color: string;
  body: string;
  ts: number;
  dayKey: string;
  dayLabel: string;
  own: boolean;
  group: boolean;
  reactions: ReactionView[];
  attachment?: AttachmentView;
  threadCount: number;
  threadId?: string;
  threadLastTs?: number;
  threadParticipants: ThreadParticipant[];
};

type RawMessageContent = {
  body?: string;
  msgtype?: string;
  url?: string;
  filename?: string;
  file?: EncryptedAttachment;
  info?: {
    mimetype?: string;
    size?: number;
    duration?: number;
  };
};

type RawReactionContent = {
  "m.relates_to"?: {
    rel_type?: string;
    event_id?: string;
    key?: string;
  };
};

export function localPart(userId: string): string {
  return userId.replace(/^@/, "").split(":")[0] || "user";
}

export function initialsFor(name: string): string {
  const parts = name.replace(/^@/, "").split(/[\s._-]+/).filter(Boolean);
  if (parts.length === 0) {
    return "?";
  }
  if (parts.length === 1) {
    return parts[0].slice(0, 1).toUpperCase();
  }
  return (parts[0][0] + parts[parts.length - 1][0]).toUpperCase();
}

export function colorFor(value: string): string {
  let hash = 0;
  for (let index = 0; index < value.length; index += 1) {
    hash = (hash * 31 + value.charCodeAt(index)) % AVATAR_COLORS.length;
  }
  return AVATAR_COLORS[Math.abs(hash) % AVATAR_COLORS.length];
}

function dayKeyFor(ts: number): string {
  const date = new Date(ts);
  return `${date.getFullYear()}-${date.getMonth()}-${date.getDate()}`;
}

function dayLabelFor(ts: number): string {
  const date = new Date(ts);
  if (dayKeyFor(ts) === dayKeyFor(Date.now())) {
    return "Today";
  }
  return date.toLocaleDateString(undefined, { month: "short", day: "numeric", year: "numeric" });
}

export function timeFor(ts: number): string {
  return new Date(ts).toLocaleTimeString(undefined, { hour: "2-digit", minute: "2-digit" });
}

export function relativeTime(ts: number): string {
  const seconds = Math.max(0, Math.round((Date.now() - ts) / 1000));
  if (seconds < 60) {
    return "just now";
  }
  if (seconds < 3600) {
    return `${Math.floor(seconds / 60)}m ago`;
  }
  if (seconds < 86400) {
    return `${Math.floor(seconds / 3600)}h ago`;
  }
  return `${Math.floor(seconds / 86400)}d ago`;
}

export function formatDuration(durationMs?: number): string {
  if (!durationMs || durationMs <= 0) {
    return "0:00";
  }
  const totalSeconds = Math.round(durationMs / 1000);
  return `${Math.floor(totalSeconds / 60)}:${String(totalSeconds % 60).padStart(2, "0")}`;
}

export function formatBytes(bytes?: number): string {
  if (bytes == null) {
    return "";
  }
  if (bytes < 1024) {
    return `${bytes} B`;
  }
  const units = ["KB", "MB", "GB"];
  let value = bytes / 1024;
  let unit = 0;
  while (value >= 1024 && unit < units.length - 1) {
    value /= 1024;
    unit += 1;
  }
  return `${value >= 10 ? value.toFixed(0) : value.toFixed(1)} ${units[unit]}`;
}

export function errorMessage(error: unknown): string {
  return error instanceof Error ? error.message : String(error);
}

export function readDirectRoomIds(client: MatrixClient): Set<string> {
  const event = client.getAccountData(EventType.Direct);
  const content = event?.getContent<Record<string, string[]>>();
  const ids = new Set<string>();
  if (content) {
    for (const rooms of Object.values(content)) {
      for (const roomId of rooms) {
        ids.add(roomId);
      }
    }
  }
  return ids;
}

export function collectReactions(
  events: MatrixEvent[],
  ownUserId: string,
): Map<string, ReactionView[]> {
  const byTarget = new Map<string, Map<string, ReactionView>>();

  for (const event of events) {
    if (event.getType() !== EventType.Reaction || event.isRedacted()) {
      continue;
    }
    const content = event.getContent<RawReactionContent>();
    const relation = content["m.relates_to"];
    if (
      !relation ||
      relation.rel_type !== RelationType.Annotation ||
      !relation.event_id ||
      !relation.key
    ) {
      continue;
    }

    let target = byTarget.get(relation.event_id);
    if (!target) {
      target = new Map<string, ReactionView>();
      byTarget.set(relation.event_id, target);
    }
    let reaction = target.get(relation.key);
    if (!reaction) {
      reaction = { key: relation.key, count: 0, active: false };
      target.set(relation.key, reaction);
    }
    reaction.count += 1;
    if (event.getSender() === ownUserId) {
      reaction.active = true;
      reaction.eventId = event.getId();
    }
  }

  const result = new Map<string, ReactionView[]>();
  for (const [targetId, target] of byTarget) {
    result.set(targetId, [...target.values()]);
  }
  return result;
}

export function threadReplyEvents(thread: Thread): MatrixEvent[] {
  const rootId = thread.rootEvent?.getId() ?? thread.id;
  return thread.events.filter((event) => event.getId() !== rootId);
}

function isMessageEvent(event: MatrixEvent): boolean {
  return event.getType() === "m.room.message" && !event.isRedacted();
}

export function collectMessages(
  room: Room,
  events: MatrixEvent[],
  client: MatrixClient | null,
  ownUserId: string,
  reactions: Map<string, ReactionView[]>,
  threadsByRoot: Map<string, Thread>,
): MessageView[] {
  const messages: MessageView[] = [];
  let previous: { senderId: string; ts: number } | null = null;

  for (const [index, event] of events.entries()) {
    if (!isMessageEvent(event)) {
      continue;
    }
    const content = event.getContent<RawMessageContent>();
    const body = content.body ?? "";
    const mediaKind =
      content.msgtype === "m.file"
        ? "file"
        : content.msgtype === "m.image"
          ? "image"
          : content.msgtype === "m.audio"
            ? "audio"
            : null;
    if (!body.trim() && mediaKind === null) {
      continue;
    }
    const senderId = event.getSender();
    if (!senderId) {
      continue;
    }

    const id = event.getId() ?? `${event.getTs()}-${index}`;
    let attachment: AttachmentView | undefined;
    if (mediaKind !== null) {
      const encrypted = Boolean(content.file);
      const filename = content.filename ?? body ?? "attachment";
      const mxcUrl = content.url ?? content.file?.url;
      attachment = {
        kind: mediaKind,
        filename,
        size: content.info?.size,
        durationMs: content.info?.duration,
        mimetype: content.info?.mimetype,
        sourceUrl:
          mxcUrl && client
            ? (client.mxcUrlToHttp(mxcUrl, undefined, undefined, undefined, false, true, true) ??
              null)
            : null,
        encrypted,
        encryptedFile: content.file,
      };
    }

    const thread = threadsByRoot.get(id);
    const replies = thread ? threadReplyEvents(thread).filter(isMessageEvent) : [];
    const threadParticipants: ThreadParticipant[] = [];
    if (thread && replies.length > 0) {
      const seen = new Set<string>();
      for (const reply of replies) {
        const replySender = reply.getSender();
        if (!replySender || seen.has(replySender)) {
          continue;
        }
        seen.add(replySender);
        const member = room.getMember(replySender);
        const name = member?.name ?? localPart(replySender);
        threadParticipants.push({
          name,
          initials: initialsFor(name),
          color: colorFor(replySender),
        });
        if (threadParticipants.length >= 2) {
          break;
        }
      }
    }

    const ts = event.getTs();
    const member = room.getMember(senderId);
    const own = senderId === ownUserId;
    const senderName = own ? "You" : (member?.name ?? localPart(senderId));
    const group =
      previous !== null &&
      previous.senderId === senderId &&
      dayKeyFor(previous.ts) === dayKeyFor(ts) &&
      ts - previous.ts < 5 * 60 * 1000;

    messages.push({
      id,
      senderId,
      senderName,
      initials: own ? "Y" : initialsFor(senderName),
      color: own ? "#9b6bd6" : colorFor(senderId),
      body,
      ts,
      dayKey: dayKeyFor(ts),
      dayLabel: dayLabelFor(ts),
      own,
      group,
      reactions: reactions.get(id) ?? [],
      attachment,
      threadCount: replies.length,
      threadId: replies.length > 0 && thread ? thread.id : undefined,
      threadLastTs: replies.length > 0 ? Math.max(...replies.map((reply) => reply.getTs())) : undefined,
      threadParticipants,
    });
    previous = { senderId, ts };
  }

  return messages;
}
