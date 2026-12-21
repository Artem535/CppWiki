import { Fragment, useEffect, useMemo, useRef, useState } from "react";
import {
  ClientEvent,
  EventType,
  RelationType,
  RoomEvent,
  createClient,
  type MatrixClient,
  type Room,
  type Thread,
} from "matrix-js-sdk";
import {
  connectChatBridge,
  type ChatBridgeClient,
  type ChatSession,
  type HuddleInfo,
} from "./chatBridge";
import {
  collectMessages,
  collectReactions,
  colorFor,
  errorMessage,
  formatDuration,
  initialsFor,
  localPart,
  readDirectRoomIds,
  relativeTime,
  type ReactionView,
  threadReplyEvents,
  timeFor,
} from "./chatModel";
import { MessageMedia, Reactions } from "./messageParts";
import { sendMatrixAttachment } from "./attachmentSend";

const RECORDING_WAVEFORM = [6, 13, 19, 10, 16, 8, 21, 12, 18, 7, 15, 11, 20, 9, 14, 6];
const HUDDLE_MESSAGE_PREFIX = "Huddle: ";

function huddleUrlFromBody(body: string): string | null {
  if (!body.startsWith(HUDDLE_MESSAGE_PREFIX)) {
    return null;
  }
  const url = body.slice(HUDDLE_MESSAGE_PREFIX.length).trim();
  try {
    const parsed = new URL(url);
    return parsed.protocol === "https:" && parsed.host ? url : null;
  } catch {
    return null;
  }
}

function SearchIcon() {
  return (
    <svg width="13" height="13" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round">
      <circle cx="11" cy="11" r="8" />
      <path d="m21 21-4.3-4.3" />
    </svg>
  );
}

function ComposeIcon() {
  return (
    <svg width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round">
      <path d="M12 20h9" />
      <path d="M16.5 3.5a2.12 2.12 0 0 1 3 3L7 19l-4 1 1-4Z" />
    </svg>
  );
}

function ThreadsIcon() {
  return (
    <svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round">
      <path d="M21 15a4 4 0 0 1-4 4H8l-5 3V7a4 4 0 0 1 4-4h10a4 4 0 0 1 4 4Z" />
      <path d="M8 9h8" />
      <path d="M8 13h5" />
    </svg>
  );
}

function HuddlesIcon() {
  return (
    <svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round">
      <path d="M3 18v-6a9 9 0 0 1 18 0v6" />
      <path d="M21 19a2 2 0 0 1-2 2h-1a2 2 0 0 1-2-2v-3a2 2 0 0 1 2-2h3Z" />
      <path d="M3 19a2 2 0 0 0 2 2h1a2 2 0 0 0 2-2v-3a2 2 0 0 0-2-2H3Z" />
    </svg>
  );
}

function DraftsIcon() {
  return (
    <svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round">
      <path d="M12 20h9" />
      <path d="M16.5 3.5a2.12 2.12 0 0 1 3 3L7 19l-4 1 1-4Z" />
    </svg>
  );
}

function PlusIcon() {
  return (
    <svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round">
      <path d="M12 5v14" />
      <path d="M5 12h14" />
    </svg>
  );
}

function HuddleIcon() {
  return (
    <svg width="15" height="15" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round">
      <path d="M3 18v-6a9 9 0 0 1 18 0v6" />
      <path d="M21 19a2 2 0 0 1-2 2h-1a2 2 0 0 1-2-2v-3a2 2 0 0 1 2-2h3Z" />
      <path d="M3 19a2 2 0 0 0 2 2h1a2 2 0 0 0 2-2v-3a2 2 0 0 0-2-2H3Z" />
    </svg>
  );
}

function SendIcon() {
  return (
    <svg width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round">
      <path d="m22 2-7 20-4-9-9-4Z" />
      <path d="M22 2 11 13" />
    </svg>
  );
}

function MicIcon() {
  return (
    <svg width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round">
      <path d="M12 2a3 3 0 0 0-3 3v7a3 3 0 0 0 6 0V5a3 3 0 0 0-3-3Z" />
      <path d="M19 10v2a7 7 0 0 1-14 0v-2" />
      <path d="M12 19v3" />
    </svg>
  );
}

function EmojiIcon() {
  return (
    <svg width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round">
      <circle cx="12" cy="12" r="9" />
      <path d="M8 14s1.5 2 4 2 4-2 4-2" />
      <path d="M9 9h.01" />
      <path d="M15 9h.01" />
    </svg>
  );
}

export default function ChatApp() {
  const [session, setSession] = useState<ChatSession | null>(null);
  const [waiting, setWaiting] = useState(true);
  const [error, setError] = useState("");
  const [cryptoWarning, setCryptoWarning] = useState("");
  const [rooms, setRooms] = useState<Room[]>([]);
  const [directRoomIds, setDirectRoomIds] = useState<Set<string>>(new Set());
  const [activeRoomId, setActiveRoomId] = useState("");
  const [joinedSynced, setJoinedSynced] = useState(false);
  const [revision, setRevision] = useState(0);
  const [search, setSearch] = useState("");
  const [draft, setDraft] = useState("");
  const [sending, setSending] = useState(false);
  const [toast, setToast] = useState("");
  const [openThreadId, setOpenThreadId] = useState<string | null>(null);
  const [threadDraft, setThreadDraft] = useState("");
  const [threadSending, setThreadSending] = useState(false);
  const [alsoSend, setAlsoSend] = useState(false);
  const [uploading, setUploading] = useState(false);
  const [recording, setRecording] = useState(false);
  const [recordingSeconds, setRecordingSeconds] = useState(0);
  const [huddleBusy, setHuddleBusy] = useState(false);
  const [huddle, setHuddle] = useState<(HuddleInfo & { roomId: string }) | null>(null);

  const clientRef = useRef<MatrixClient | null>(null);
  const bridgeRef = useRef<ChatBridgeClient | null>(null);
  const huddleWaitersRef = useRef<
    Array<{ resolve: (huddle: HuddleInfo) => void; reject: (error: Error) => void }>
  >([]);
  const messagesRef = useRef<HTMLDivElement | null>(null);
  const threadBodyRef = useRef<HTMLDivElement | null>(null);
  const fileInputRef = useRef<HTMLInputElement | null>(null);
  const mediaRecorderRef = useRef<MediaRecorder | null>(null);
  const mediaStreamRef = useRef<MediaStream | null>(null);
  const recordingChunksRef = useRef<Blob[]>([]);
  const recordingTimerRef = useRef<number | null>(null);
  const recordingSecondsRef = useRef(0);
  const recordingSendRef = useRef(false);

  useEffect(() => {
    let disposed = false;
    let bridge: ChatBridgeClient | null = null;
    let cleanups: Array<() => void> = [];

    connectChatBridge()
      .then((connected) => {
        if (disposed) {
          return;
        }
        bridge = connected;
        bridgeRef.current = connected;
        cleanups = [
          connected.onSessionReady((ready) => {
            if (disposed) {
              return;
            }
            setWaiting(false);
            setError("");
            setSession(ready);
          }),
          connected.onSessionFailed((message) => {
            if (disposed) {
              return;
            }
            setWaiting(false);
            setError(message);
          }),
          connected.onSessionCleared(() => {
            if (disposed) {
              return;
            }
            setSession(null);
            setWaiting(false);
            setError("Signed out of CppWiki. Sign in to CppWiki to open chat.");
            setRooms([]);
            setDirectRoomIds(new Set());
            setActiveRoomId("");
            setHuddle(null);
          }),
          connected.onHuddleReady((ready) => {
            const waiter = huddleWaitersRef.current.shift();
            if (waiter) {
              waiter.resolve(ready);
            }
          }),
          connected.onHuddleFailed((message) => {
            const waiter = huddleWaitersRef.current.shift();
            if (waiter) {
              waiter.reject(new Error(message));
            } else {
              setToast(message);
            }
          }),
        ];
        bridge.requestSession();
      })
      .catch((connectionError: unknown) => {
        if (!disposed) {
          setWaiting(false);
          setError(errorMessage(connectionError));
        }
      });

    return () => {
      disposed = true;
      bridgeRef.current = null;
      for (const cleanup of cleanups) {
        cleanup();
      }
      cleanups = [];
    };
  }, []);

  useEffect(() => {
    if (!session) {
      return;
    }

    let cancelled = false;
    const client = createClient({
      baseUrl: session.homeserver,
      accessToken: session.accessToken,
      userId: session.userId,
      deviceId: session.deviceId,
    });
    clientRef.current = client;
    setJoinedSynced(false);
    setRooms([]);
    setDirectRoomIds(new Set());

    const handleUpdate = () => {
      if (cancelled) {
        return;
      }
      setRooms([...client.getRooms()]);
      setDirectRoomIds(readDirectRoomIds(client));
      setRevision((value) => value + 1);
    };

    const handleSync = (state: unknown) => {
      if (cancelled) {
        return;
      }
      if (String(state) === "PREPARED") {
        setJoinedSynced(true);
        handleUpdate();
      }
    };

    const handleTimeline = () => handleUpdate();
    client.on(ClientEvent.Sync, handleSync);
    client.on(RoomEvent.Timeline, handleTimeline);
    client.on(ClientEvent.Room, handleUpdate);

    const start = async () => {
      try {
        await client.initRustCrypto({ useIndexedDB: true });
      } catch (cryptoError: unknown) {
        if (!cancelled) {
          setCryptoWarning(errorMessage(cryptoError));
        }
      }
      if (cancelled) {
        return;
      }
      try {
        await client.startClient({ initialSyncLimit: 20 });
      } catch (startError: unknown) {
        if (!cancelled) {
          setError(errorMessage(startError));
        }
      }
    };
    void start();

    return () => {
      cancelled = true;
      client.stopClient();
      client.removeAllListeners();
      if (clientRef.current === client) {
        clientRef.current = null;
      }
    };
  }, [session]);

  const joinedRooms = useMemo(() => {
    return rooms
      .filter((room) => room.getMyMembership() === "join")
      .sort((left, right) => {
        const leftTs = left.getLastLiveEvent()?.getTs() ?? 0;
        const rightTs = right.getLastLiveEvent()?.getTs() ?? 0;
        return rightTs - leftTs;
      });
  }, [rooms, revision]);

  useEffect(() => {
    if (joinedRooms.length === 0) {
      if (activeRoomId) {
        setActiveRoomId("");
      }
      return;
    }
    if (!joinedRooms.some((room) => room.roomId === activeRoomId)) {
      setActiveRoomId(joinedRooms[0].roomId);
    }
  }, [joinedRooms, activeRoomId]);

  const activeRoom = joinedRooms.find((room) => room.roomId === activeRoomId) ?? null;

  const mainEvents = useMemo(() => {
    if (!activeRoom) {
      return [];
    }
    const replyIds = new Set<string>();
    for (const thread of activeRoom.getThreads()) {
      const rootId = thread.rootEvent?.getId() ?? thread.id;
      for (const event of thread.events) {
        const eventId = event.getId();
        if (eventId && eventId !== rootId) {
          replyIds.add(eventId);
        }
      }
    }
    return activeRoom
      .getLiveTimeline()
      .getEvents()
      .filter((event) => !replyIds.has(event.getId() ?? ""));
  }, [activeRoom, revision]);

  const threadsByRoot = useMemo(() => {
    const threads = new Map<string, Thread>();
    if (activeRoom) {
      for (const thread of activeRoom.getThreads()) {
        threads.set(thread.rootEvent?.getId() ?? thread.id, thread);
      }
    }
    return threads;
  }, [activeRoom, revision]);

  const reactionMap = useMemo(() => {
    if (!activeRoom || !session) {
      return new Map<string, ReactionView[]>();
    }
    const events = [
      ...activeRoom.getLiveTimeline().getEvents(),
      ...activeRoom.getThreads().flatMap((thread) => thread.events),
    ];
    return collectReactions(events, session.userId);
  }, [activeRoom, session, revision]);

  const activeMessages = useMemo(
    () =>
      activeRoom && session
        ? collectMessages(
            activeRoom,
            mainEvents,
            clientRef.current,
            session.userId,
            reactionMap,
            threadsByRoot,
          )
        : [],
    [activeRoom, mainEvents, reactionMap, revision, session, threadsByRoot],
  );

  const openThread =
    openThreadId && activeRoom
      ? (activeRoom.getThread(openThreadId) ?? threadsByRoot.get(openThreadId) ?? null)
      : null;

  const openThreadParent = useMemo(() => {
    if (!activeRoom || !openThreadId || !session) {
      return null;
    }
    const fromMain = activeMessages.find((message) => message.id === openThreadId);
    if (fromMain) {
      return fromMain;
    }
    if (!openThread?.rootEvent) {
      return null;
    }
    return (
      collectMessages(
        activeRoom,
        [openThread.rootEvent],
        clientRef.current,
        session.userId,
        reactionMap,
        threadsByRoot,
      )[0] ?? null
    );
  }, [activeMessages, activeRoom, openThread, openThreadId, reactionMap, session, threadsByRoot]);

  const threadReplies = useMemo(() => {
    if (!activeRoom || !openThread || !session) {
      return [];
    }
    return collectMessages(
      activeRoom,
      threadReplyEvents(openThread),
      clientRef.current,
      session.userId,
      reactionMap,
      new Map<string, Thread>(),
    );
  }, [activeRoom, openThread, reactionMap, revision, session]);

  useEffect(() => {
    setOpenThreadId(null);
    setThreadDraft("");
    setAlsoSend(false);
  }, [activeRoomId]);

  useEffect(() => {
    const element = messagesRef.current;
    if (element) {
      element.scrollTop = element.scrollHeight;
    }
  }, [activeRoomId, activeMessages.length]);

  useEffect(() => {
    const element = threadBodyRef.current;
    if (element) {
      element.scrollTop = element.scrollHeight;
    }
  }, [openThreadId, threadReplies.length]);

  useEffect(() => {
    return () => {
      recordingSendRef.current = false;
      if (recordingTimerRef.current !== null) {
        window.clearInterval(recordingTimerRef.current);
        recordingTimerRef.current = null;
      }
      mediaStreamRef.current?.getTracks().forEach((track) => track.stop());
      const recorder = mediaRecorderRef.current;
      if (recorder && recorder.state !== "inactive") {
        recorder.stop();
      }
    };
  }, []);

  useEffect(() => {
    if (!mediaRecorderRef.current) {
      return;
    }
    recordingSendRef.current = false;
    if (mediaRecorderRef.current.state !== "inactive") {
      mediaRecorderRef.current.stop();
    }
  }, [activeRoomId]);

  useEffect(() => {
    if (!toast) {
      return;
    }
    const timeout = window.setTimeout(() => setToast(""), 2400);
    return () => window.clearTimeout(timeout);
  }, [toast]);

  const query = search.trim().toLowerCase();
  const channelRooms = joinedRooms.filter(
    (room) => !directRoomIds.has(room.roomId) && room.name.toLowerCase().includes(query),
  );
  const dmRooms = joinedRooms.filter(
    (room) => directRoomIds.has(room.roomId) && room.name.toLowerCase().includes(query),
  );

  const notify = (message: string) => setToast(message);

  const startHuddle = async () => {
    const bridge = bridgeRef.current;
    const client = clientRef.current;
    if (!activeRoomId || !activeRoom) {
      notify("Open a room to start a Huddle.");
      return;
    }
    if (!bridge || !client) {
      notify("Chat is not ready; the Huddle was not started.");
      return;
    }
    if (huddleBusy) {
      return;
    }

    setHuddleBusy(true);
    try {
      const ready = await new Promise<HuddleInfo>((resolve, reject) => {
        huddleWaitersRef.current.push({ resolve, reject });
        bridge.requestHuddle();
      });
      try {
        await client.sendTextMessage(activeRoom.roomId, `Huddle: ${ready.invitationUrl}`);
      } catch (sendError: unknown) {
        notify(`Huddle started, but the invitation message failed: ${errorMessage(sendError)}`);
      }
      setHuddle({ ...ready, roomId: activeRoom.roomId });
      bridge.openHuddle(ready.invitationUrl);
    } catch (huddleError: unknown) {
      notify(`Could not start Huddle: ${errorMessage(huddleError)}`);
    } finally {
      setHuddleBusy(false);
    }
  };

  const sendDraft = async () => {
    const client = clientRef.current;
    const text = draft.trim();
    if (!client || !activeRoom || !text || sending) {
      return;
    }
    setSending(true);
    try {
      await client.sendTextMessage(activeRoom.roomId, text);
      setDraft("");
    } catch (sendError: unknown) {
      notify(`Could not send: ${errorMessage(sendError)}`);
    } finally {
      setSending(false);
    }
  };

  const sendThreadReply = async () => {
    const client = clientRef.current;
    const text = threadDraft.trim();
    if (!client || !activeRoom || !openThreadId || !text || threadSending) {
      return;
    }
    setThreadSending(true);
    try {
      await client.sendTextMessage(activeRoom.roomId, openThreadId, text);
      if (alsoSend) {
        await client.sendTextMessage(activeRoom.roomId, text);
      }
      setThreadDraft("");
    } catch (sendError: unknown) {
      notify(`Could not send thread reply: ${errorMessage(sendError)}`);
    } finally {
      setThreadSending(false);
    }
  };

  const uploadFile = async (file: File) => {
    const client = clientRef.current;
    if (!client || !activeRoom) {
      notify("Chat is not ready; the file was not uploaded.");
      return;
    }
    setUploading(true);
    try {
      await sendMatrixAttachment(client, activeRoom, file, { filename: file.name });
    } catch (uploadError: unknown) {
      notify(`Could not upload ${file.name}: ${errorMessage(uploadError)}`);
    } finally {
      setUploading(false);
    }
  };

  const uploadVoice = async (blob: Blob, durationMs: number, extension: string) => {
    const client = clientRef.current;
    if (!client || !activeRoom) {
      notify("Chat is not ready; the voice clip was not sent.");
      return;
    }
    setUploading(true);
    try {
      await sendMatrixAttachment(client, activeRoom, blob, {
        kind: "audio",
        filename: `voice-message-${Date.now()}.${extension}`,
        mimetype: blob.type || "audio/webm",
        body: "Voice message",
        durationMs,
      });
    } catch (uploadError: unknown) {
      notify(`Could not send the voice clip: ${errorMessage(uploadError)}`);
    } finally {
      setUploading(false);
    }
  };

  const clearRecordingTimer = () => {
    if (recordingTimerRef.current !== null) {
      window.clearInterval(recordingTimerRef.current);
      recordingTimerRef.current = null;
    }
  };

  const startRecording = async () => {
    const client = clientRef.current;
    if (!client || !activeRoom || recording) {
      return;
    }
    if (typeof MediaRecorder === "undefined" || !navigator.mediaDevices?.getUserMedia) {
      notify("Microphone capture is not available in this build.");
      return;
    }

    let stream: MediaStream | null = null;
    try {
      stream = await navigator.mediaDevices.getUserMedia({ audio: true });
      if (clientRef.current === null) {
        stream.getTracks().forEach((track) => track.stop());
        return;
      }
      const recorder = new MediaRecorder(stream);
      const chunks: Blob[] = [];
      recordingChunksRef.current = chunks;
      recordingSendRef.current = false;
      recordingSecondsRef.current = 0;
      setRecordingSeconds(0);
      mediaStreamRef.current = stream;
      mediaRecorderRef.current = recorder;

      recorder.ondataavailable = (event) => {
        if (event.data.size > 0) {
          chunks.push(event.data);
        }
      };
      recorder.onstop = () => {
        clearRecordingTimer();
        stream?.getTracks().forEach((track) => track.stop());
        mediaStreamRef.current = null;
        mediaRecorderRef.current = null;
        setRecording(false);

        if (!recordingSendRef.current || chunks.length === 0) {
          return;
        }
        const mime = recorder.mimeType || "audio/webm";
        const extension = mime.includes("ogg") ? "ogg" : mime.includes("mp4") ? "m4a" : "webm";
        const durationMs = Math.max(1000, recordingSecondsRef.current * 1000);
        void uploadVoice(new Blob(chunks, { type: mime }), durationMs, extension);
      };

      recorder.start();
      setRecording(true);
      clearRecordingTimer();
      recordingTimerRef.current = window.setInterval(() => {
        recordingSecondsRef.current += 1;
        setRecordingSeconds(recordingSecondsRef.current);
      }, 1000);
    } catch (recordError: unknown) {
      stream?.getTracks().forEach((track) => track.stop());
      notify(`Could not start voice recording: ${errorMessage(recordError)}`);
    }
  };

  const finishRecording = (send: boolean) => {
    const recorder = mediaRecorderRef.current;
    if (!recorder) {
      return;
    }
    recordingSendRef.current = send;
    if (recorder.state !== "inactive") {
      recorder.stop();
    }
  };

  const toggleReaction = async (targetEventId: string, key: string) => {
    const client = clientRef.current;
    if (!client || !activeRoom) {
      return;
    }
    const existing = (reactionMap.get(targetEventId) ?? []).find((reaction) => reaction.key === key);
    try {
      if (existing?.active && existing.eventId) {
        await client.redactEvent(activeRoom.roomId, existing.eventId);
        return;
      }
      if (existing?.active) {
        notify("That reaction is still loading; try again in a moment.");
        return;
      }
      await client.sendEvent(activeRoom.roomId, EventType.Reaction, {
        "m.relates_to": {
          rel_type: RelationType.Annotation,
          event_id: targetEventId,
          key,
        },
      });
    } catch (reactionError: unknown) {
      notify(`Could not update reaction: ${errorMessage(reactionError)}`);
    }
  };

  if (!session) {
    return (
      <div className="app">
        <div className="auth">
          <div className="auth-card">
            <h1>Chat</h1>
            <p className="auth-copy">
              Your CppWiki login opens Matrix automatically. There is no separate chat password.
            </p>
            <div className="auth-status">
              {error || (waiting ? "Connecting your CppWiki session…" : "Sign in to CppWiki, then return to Chat.")}
            </div>
          </div>
        </div>
      </div>
    );
  }

  const userName = localPart(session.userId);
  const activeIsDirect = activeRoom ? directRoomIds.has(activeRoom.roomId) : false;
  const activeMembers = activeRoom ? activeRoom.getJoinedMembers() : [];

  return (
    <div className="app">
      <div className="slack">
        <aside className="sidebar">
          <div className="ws-head">
            <span className="ws-avatar">C</span>
            <span className="ws-name">CppWiki</span>
            <button className="ws-compose" type="button" title="New message" onClick={() => notify("Starting a new conversation — next slice")}>
              <ComposeIcon />
            </button>
          </div>
          <div className="ws-search">
            <SearchIcon />
            <input
              type="search"
              value={search}
              onChange={(event) => setSearch(event.target.value)}
              placeholder="Search CppWiki"
              aria-label="Search rooms"
            />
          </div>
          <div className="sidebar-scroll">
            <nav className="side-nav">
              <button className="nav-row" type="button" onClick={() => notify("Threads — next slice")}>
                <ThreadsIcon />
                <span className="nav-label">Threads</span>
              </button>
              <button className="nav-row" type="button" onClick={() => void startHuddle()}>
                <HuddlesIcon />
                <span className="nav-label">Huddles</span>
              </button>
              <button className="nav-row" type="button" onClick={() => notify("Drafts & sent — next slice")}>
                <DraftsIcon />
                <span className="nav-label">Drafts &amp; sent</span>
              </button>
            </nav>
            <div className="side-section">
              <div className="section-head">
                Channels
                <button className="plus" type="button" onClick={() => notify("Creating a channel — next slice")}>
                  <PlusIcon />
                </button>
              </div>
              <div>
                {channelRooms.map((room) => {
                  const active = room.roomId === activeRoomId;
                  const unread = !active && room.getUnreadNotificationCount() > 0;
                  return (
                    <button
                      key={room.roomId}
                      className={`side-row${active ? " active" : ""}${unread ? " unread" : ""}`}
                      type="button"
                      onClick={() => setActiveRoomId(room.roomId)}
                    >
                      <span className="hash">#</span>
                      <span className="side-name">{room.name || room.roomId}</span>
                      {unread ? <span className="unread-dot" /> : null}
                    </button>
                  );
                })}
              </div>
            </div>
            <div className="side-section">
              <div className="section-head">
                Direct messages
                <button className="plus" type="button" onClick={() => notify("Starting a DM — next slice")}>
                  <PlusIcon />
                </button>
              </div>
              <div>
                {dmRooms.map((room) => {
                  const active = room.roomId === activeRoomId;
                  const unread = !active && room.getUnreadNotificationCount() > 0;
                  return (
                    <button
                      key={room.roomId}
                      className={`side-row${active ? " active" : ""}${unread ? " unread" : ""}`}
                      type="button"
                      onClick={() => setActiveRoomId(room.roomId)}
                    >
                      <span className="dm-avatar" style={{ background: colorFor(room.roomId) }}>
                        {initialsFor(room.name || "DM")}
                        <span className="presence online" />
                      </span>
                      <span className="side-name">{room.name || room.roomId}</span>
                      {unread ? <span className="unread-dot" /> : null}
                    </button>
                  );
                })}
              </div>
            </div>
          </div>
          <div className="profile">
            <span className="profile-avatar">
              {initialsFor(userName)}
              <span className="presence online" />
            </span>
            <div className="profile-info">
              <div className="profile-name">{userName}</div>
              <div className="profile-status">Active</div>
            </div>
          </div>
        </aside>

        <main className="channel">
          <header className="channel-head">
            <div className="channel-title">
              {activeRoom && !activeIsDirect ? <span className="big-hash">#</span> : null}
              <h1>{activeRoom ? activeRoom.name || activeRoom.roomId : "CppWiki"}</h1>
            </div>
            <div className="head-actions">
              <button
                className={`huddle-btn${huddle?.roomId === activeRoomId ? " in-huddle" : ""}`}
                type="button"
                title={huddleBusy ? "Starting a Huddle…" : "Start a Huddle"}
                disabled={huddleBusy || !activeRoom}
                onClick={() => void startHuddle()}
              >
                <HuddleIcon />
                <span>{huddleBusy ? "Starting…" : "Huddle"}</span>
              </button>
              <div className="member-stack">
                {activeMembers.slice(0, 3).map((member) => {
                  const memberName = member.name || localPart(member.userId);
                  return (
                    <span
                      key={member.userId}
                      className="mini"
                      style={{ background: colorFor(member.userId) }}
                      title={memberName}
                    >
                      {initialsFor(memberName)}
                    </span>
                  );
                })}
              </div>
              <span className="member-count">{activeRoom ? activeRoom.getJoinedMemberCount() : 0}</span>
            </div>
          </header>

          {huddle?.roomId === activeRoomId ? (
            <div className="huddle-banner">
              <span className="live" />
              <div className="banner-copy">
                <strong>Huddle is live</strong>
                <span> · invitation posted in this room</span>
              </div>
              <button
                className="join-btn"
                type="button"
                onClick={() => bridgeRef.current?.openHuddle(huddle.invitationUrl)}
              >
                Join
              </button>
              <button className="join-btn leave" type="button" onClick={() => setHuddle(null)}>
                Hide
              </button>
            </div>
          ) : null}

          <div className="channel-body">
            <section className="message-area">
              {error ? <div className="error-banner">{error}</div> : null}
              {cryptoWarning ? (
                <div className="error-banner">
                  End-to-end encryption could not be initialised: {cryptoWarning}
                </div>
              ) : null}
              <div className="messages-wrap">
                <div className="messages" ref={messagesRef}>
                  {!activeRoom ? (
                    <div className="chat-loading">No rooms yet. Join or create a Matrix room to start.</div>
                  ) : activeMessages.length === 0 ? (
                    <div className="chat-loading">
                      {joinedSynced ? "No messages yet." : "Connecting to Matrix…"}
                    </div>
                  ) : (
                    activeMessages.map((message, index) => {
                      const showDay =
                        index === 0 || activeMessages[index - 1].dayKey !== message.dayKey;
                      return (
                        <Fragment key={message.id}>
                          {showDay ? <div className="day-divider">{message.dayLabel}</div> : null}
                          <div
                            className={`message${message.group ? " grouped" : ""}${message.own ? " own" : ""}`}
                          >
                            <span
                              className="msg-avatar"
                              style={{ background: message.color }}
                              aria-hidden="true"
                            >
                              {message.initials}
                            </span>
                            <div className="msg-body">
                              {!message.group ? (
                                <div className="author-row">
                                  <span className="author-name">{message.senderName}</span>
                                  <span className="msg-time">{timeFor(message.ts)}</span>
                                </div>
                              ) : null}
                              {message.attachment ? (
                                <MessageMedia media={message.attachment} client={clientRef.current} />
                              ) : huddleUrlFromBody(message.body) ? (
                                <div className="msg-text">
                                  <button
                                    className="huddle-link"
                                    type="button"
                                    onClick={() =>
                                      bridgeRef.current?.openHuddle(huddleUrlFromBody(message.body) ?? "")
                                    }
                                  >
                                    Join Huddle
                                  </button>
                                </div>
                              ) : (
                                <div className="msg-text">{message.body}</div>
                              )}
                              <Reactions
                                reactions={message.reactions}
                                onToggle={(key) => void toggleReaction(message.id, key)}
                              />
                              {message.threadCount > 0 && message.threadId ? (
                                <div className="message-meta">
                                  <button
                                    className="thread-replies"
                                    type="button"
                                    onClick={() => setOpenThreadId(message.threadId ?? null)}
                                  >
                                    <span className="reply-avatars">
                                      {message.threadParticipants.map((participant, participantIndex) => (
                                        <span
                                          key={`${participant.name}-${participantIndex}`}
                                          style={{ background: participant.color }}
                                          title={participant.name}
                                        >
                                          {participant.initials}
                                        </span>
                                      ))}
                                    </span>
                                    {message.threadCount} replies
                                    {message.threadLastTs ? (
                                      <span className="thread-last">
                                        · last reply {relativeTime(message.threadLastTs)}
                                      </span>
                                    ) : null}
                                  </button>
                                </div>
                              ) : null}
                            </div>
                            <div className="msg-actions">
                              <button
                                type="button"
                                title="React with 👍"
                                onClick={() => void toggleReaction(message.id, "👍")}
                              >
                                👍
                              </button>
                              <button
                                type="button"
                                title="Reply in thread"
                                onClick={() => setOpenThreadId(message.id)}
                              >
                                Reply
                              </button>
                            </div>
                          </div>
                        </Fragment>
                      );
                    })
                  )}
                </div>
              </div>
              {activeRoom ? (
                <div className="composer-wrap">
                  <div className="format-bar">
                    <button type="button" title="Bold"><strong>B</strong></button>
                    <button type="button" title="Italic"><em>I</em></button>
                    <button type="button" title="Strikethrough"><span style={{ textDecoration: "line-through" }}>S</span></button>
                    <span className="sep" />
                    <button
                      type="button"
                      title="Attach a file"
                      disabled={uploading || recording}
                      onClick={() => fileInputRef.current?.click()}
                    >
                      <PlusIcon />
                    </button>
                  </div>
                  <div className="composer">
                    {recording ? (
                      <div className="recording">
                        <span className="rec-dot" />
                        <span className="rec-label">{formatDuration(recordingSeconds * 1000)}</span>
                        <span className="waveform" aria-hidden="true">
                          {RECORDING_WAVEFORM.map((height, index) => (
                            <span key={index} style={{ height }} />
                          ))}
                        </span>
                        <span className="spacer" />
                        <button
                          className="rec-action"
                          type="button"
                          onClick={() => finishRecording(false)}
                        >
                          Cancel
                        </button>
                        <button
                          className="rec-action stop"
                          type="button"
                          onClick={() => finishRecording(true)}
                        >
                          Send
                        </button>
                      </div>
                    ) : (
                      <>
                        <textarea
                          value={draft}
                          onChange={(event) => setDraft(event.target.value)}
                          onKeyDown={(event) => {
                            if (event.key === "Enter" && !event.shiftKey) {
                              event.preventDefault();
                              void sendDraft();
                            }
                          }}
                          rows={2}
                          placeholder={`Message ${activeIsDirect ? "" : "#"}${activeRoom.name || activeRoom.roomId}`}
                          aria-label="Message"
                        />
                        <div className="composer-bottom">
                          <button
                            className="icon-btn"
                            type="button"
                            title="Attach a file"
                            disabled={uploading || recording}
                            onClick={() => fileInputRef.current?.click()}
                          >
                            <PlusIcon />
                          </button>
                          <button className="icon-btn" type="button" title="Emoji" onClick={() => notify("Emoji picker — next slice")}>
                            <EmojiIcon />
                          </button>
                          <button className="icon-btn" type="button" title="Mention" onClick={() => notify("Mentions — next slice")}>
                            @
                          </button>
                          <button
                            className="icon-btn"
                            type="button"
                            title="Record a voice clip"
                            disabled={uploading || recording}
                            onClick={() => void startRecording()}
                          >
                            <MicIcon />
                          </button>
                          <span className="spacer" />
                          <button
                            className="send"
                            type="button"
                            disabled={sending || uploading || draft.trim().length === 0}
                            onClick={() => void sendDraft()}
                          >
                            <SendIcon />
                            Send
                          </button>
                        </div>
                      </>
                    )}
                  </div>
                  <div className="composer-hint">
                    {uploading
                      ? "Uploading attachment…"
                      : <><kbd>Enter</kbd> to send · <kbd>Shift</kbd>+<kbd>Enter</kbd> for a new line</>}
                  </div>
                </div>
              ) : null}
            </section>

            {openThreadId && openThreadParent ? (
              <aside className="thread-panel">
                <div className="thread-head">
                  <span>Thread</span>
                  <button
                    className="thread-close"
                    type="button"
                    title="Close thread"
                    aria-label="Close thread"
                    onClick={() => setOpenThreadId(null)}
                  >
                    ×
                  </button>
                </div>
                <div className="thread-context">
                  {activeIsDirect ? "" : "#"}
                  {activeRoom?.name}
                </div>
                <div className="thread-body" ref={threadBodyRef}>
                  <div className="thread-parent message">
                    <span
                      className="msg-avatar"
                      style={{ background: openThreadParent.color }}
                      aria-hidden="true"
                    >
                      {openThreadParent.initials}
                    </span>
                    <div className="msg-body">
                      <div className="author-row">
                        <span className="author-name">{openThreadParent.senderName}</span>
                        <span className="msg-time">{timeFor(openThreadParent.ts)}</span>
                      </div>
                      {openThreadParent.attachment ? (
                        <MessageMedia media={openThreadParent.attachment} client={clientRef.current} />
                      ) : (
                        <div className="msg-text">{openThreadParent.body}</div>
                      )}
                      <Reactions
                        reactions={openThreadParent.reactions}
                        onToggle={(key) => void toggleReaction(openThreadParent.id, key)}
                      />
                    </div>
                  </div>
                  <div className="thread-count">{threadReplies.length} replies</div>
                  {threadReplies.map((reply) => (
                    <div className="thread-message" key={reply.id}>
                      <span
                        className="msg-avatar"
                        style={{ background: reply.color }}
                        aria-hidden="true"
                      >
                        {reply.initials}
                      </span>
                      <div className="msg-body">
                        <div className="author-row">
                          <span className="author-name">{reply.senderName}</span>
                          <span className="msg-time">{timeFor(reply.ts)}</span>
                        </div>
                        {reply.attachment ? (
                          <MessageMedia media={reply.attachment} client={clientRef.current} />
                        ) : (
                          <div className="msg-text">{reply.body}</div>
                        )}
                        <Reactions
                          reactions={reply.reactions}
                          onToggle={(key) => void toggleReaction(reply.id, key)}
                        />
                      </div>
                    </div>
                  ))}
                </div>
                <div className="thread-reply-wrap">
                  <div className="thread-reply">
                    <textarea
                      value={threadDraft}
                      onChange={(event) => setThreadDraft(event.target.value)}
                      onKeyDown={(event) => {
                        if (event.key === "Enter" && !event.shiftKey) {
                          event.preventDefault();
                          void sendThreadReply();
                        }
                      }}
                      rows={1}
                      placeholder="Reply…"
                      aria-label="Reply in thread"
                    />
                    <div className="thread-reply-bottom">
                      <span className="spacer" />
                      <label className="also-send">
                        <input
                          type="checkbox"
                          checked={alsoSend}
                          onChange={(event) => setAlsoSend(event.target.checked)}
                        />
                        Also send to {activeIsDirect ? "" : "#"}
                        {activeRoom?.name}
                      </label>
                      <button
                        className="send"
                        type="button"
                        disabled={threadSending || threadDraft.trim().length === 0}
                        onClick={() => void sendThreadReply()}
                      >
                        Reply
                      </button>
                    </div>
                  </div>
                </div>
              </aside>
            ) : null}
          </div>
        </main>
      </div>
      <input
        ref={fileInputRef}
        type="file"
        className="hidden"
        onChange={(event) => {
          const file = event.target.files?.[0];
          event.target.value = "";
          if (file) {
            void uploadFile(file);
          }
        }}
      />
      <div className={`toast${toast ? " show" : ""}`} role="status">
        {toast}
      </div>
    </div>
  );
}
