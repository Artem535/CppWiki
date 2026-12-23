import { useCallback, useEffect, useRef, useState } from "react";
import { createRoot } from "react-dom/client";
import { Modal } from "../modal";
import { getWebChannelObject, parseJson } from "../webChannel";
import { MailboxPanel } from "./mailbox";
import "../plugin-ui.css";

type MailEvent = {
  id: string;
  title: string;
  start: string;
  end: string;
  kind: string;
  version: number;
};

type OutboxEntry = {
  id: string;
  subject: string;
  status: string;
  error: string;
  eventId: string;
  eventTitle: string;
  recipientCount: number;
  createdAt: string;
  updatedAt: string;
};

type MailState = {
  ok: boolean;
  error?: string;
  events: MailEvent[];
  outbox: OutboxEntry[];
  organizerConfigured: boolean;
};

type Recipient = { name: string; email: string };

type Invitation = {
  eventId: string;
  eventTitle: string;
  subject: string;
  body: string;
  ics: string;
  recipients: Recipient[];
  organizerName: string;
  organizerEmail: string;
};

type MailResult = {
  ok: boolean;
  error?: string;
  invitation?: Invitation;
  id?: string;
  cancelled?: boolean;
  sent?: number;
  failed?: number;
  imported?: number;
  updated?: number;
  removed?: number;
  skipped?: number;
  conflicts?: number;
};

type PreviewResult = MailResult & {
  status?: string;
  error?: string;
};

type MailBridge = {
  getState(callback: (json: string) => void): void;
  buildInvitation(eventId: string, callback: (json: string) => void): void;
  queueInvitation(eventId: string, callback: (json: string) => void): void;
  previewOutbox(entryId: string, callback: (json: string) => void): void;
  deleteOutbox(entryId: string, callback: (json: string) => void): void;
  copyText(text: string, callback: (json: string) => void): void;
  saveText(text: string, defaultFileName: string, callback: (json: string) => void): void;
  sendQueued(requestId: string): void;
  syncCalendar(requestId: string): void;
  listMessages(folder: string, offset: number, limit: number, requestId: string): void;
  getMessage(messageId: string, requestId: string): void;
  sendMessage(payloadJson: string, requestId: string): void;
  deleteMessage(messageId: string, requestId: string): void;
  saveAttachment(attachmentId: string, fileName: string, requestId: string): void;
  openExternal(url: string, callback: (json: string) => void): void;
  operationFinished: {
    connect(callback: (requestId: string, resultJson: string) => void): void;
    disconnect(callback: (requestId: string, resultJson: string) => void): void;
  };
};

type PreviewState = {
  invitation: Invitation;
  allowQueue: boolean;
  eventId?: string;
  status?: string;
  error?: string;
};

type Banner = { kind: "info" | "error"; text: string };

function invoke<T>(call: (callback: (json: string) => void) => void): Promise<T> {
  return new Promise((resolve, reject) => {
    call((json) => {
      try {
        resolve(parseJson<T>(json));
      } catch (error) {
        reject(error instanceof Error ? error : new Error(String(error)));
      }
    });
  });
}

function errorText(error: unknown): string {
  return error instanceof Error ? error.message : String(error);
}

function formatTime(value: string): string {
  return value.replace("T", " ").slice(0, 16);
}

function kindLabel(kind: string): string {
  return kind === "personal" ? "Personal" : "Work";
}

function safeFileName(value: string): string {
  return `${value.replace(/[\\/:*?"<>|]+/g, "_").trim() || "invitation"}.ics`;
}

function statusClass(status: string): string {
  if (status === "sent") {
    return "badge badge-sent";
  }
  if (status === "error") {
    return "badge badge-error";
  }
  return "badge badge-queued";
}

function MailPage() {
  const [bridge, setBridge] = useState<MailBridge | null>(null);
  const [state, setState] = useState<MailState | null>(null);
  const [view, setView] = useState<"mailbox" | "invitations">("mailbox");
  const [banner, setBanner] = useState<Banner | null>(null);
  const [busy, setBusy] = useState<string | null>(null);
  const [selectedEventId, setSelectedEventId] = useState<string | null>(null);
  const [selectedOutboxId, setSelectedOutboxId] = useState<string | null>(null);
  const [preview, setPreview] = useState<PreviewState | null>(null);
  const [deleteTarget, setDeleteTarget] = useState<OutboxEntry | null>(null);
  const pendingOperations = useRef(
    new Map<string, { resolve: (result: MailResult) => void; reject: (error: Error) => void }>(),
  );
  const operationSequence = useRef(0);

  const load = useCallback(async () => {
    if (!bridge) {
      return;
    }
    const next = await invoke<MailState>((callback) => bridge.getState(callback));
    setState(next);
    if (next.error) {
      setBanner({ kind: "error", text: next.error });
    }
  }, [bridge]);

  useEffect(() => {
    let disposed = false;
    void getWebChannelObject<MailBridge>("cppwikiMail").then((object) => {
      if (disposed) {
        return;
      }
      if (!object) {
        setBanner({ kind: "error", text: "The Mail web bridge is not available." });
        return;
      }
      setBridge(object);
    });
    return () => {
      disposed = true;
    };
  }, []);

  useEffect(() => {
    if (!bridge) {
      return;
    }
    void load().catch((error) => setBanner({ kind: "error", text: errorText(error) }));
  }, [bridge, load]);

  useEffect(() => {
    if (!bridge) {
      return;
    }
    const handler = (requestId: string, resultJson: string) => {
      const pending = pendingOperations.current.get(requestId);
      if (!pending) {
        return;
      }
      pendingOperations.current.delete(requestId);
      try {
        pending.resolve(parseJson<MailResult>(resultJson));
      } catch (error) {
        pending.reject(error instanceof Error ? error : new Error(String(error)));
      }
    };
    bridge.operationFinished.connect(handler);
    return () => {
      bridge.operationFinished.disconnect(handler);
    };
  }, [bridge]);

  const run = async <T,>(
    label: string,
    action: () => Promise<T>,
    onSuccess: (result: T) => Promise<void> | void,
  ) => {
    setBusy(label);
    setBanner(null);
    try {
      const result = await action();
      await onSuccess(result);
    } catch (error) {
      setBanner({ kind: "error", text: errorText(error) });
    } finally {
      setBusy(null);
    }
  };

  const selectedEvent = state?.events.find((event) => event.id === selectedEventId) ?? null;
  const selectedOutbox = state?.outbox.find((entry) => entry.id === selectedOutboxId) ?? null;

  const runEwsOperation = (method: "sendQueued" | "syncCalendar"): Promise<MailResult> =>
    new Promise((resolve, reject) => {
      if (!bridge) {
        reject(new Error("The Mail bridge is not available."));
        return;
      }
      const requestId = `${Date.now()}-${++operationSequence.current}`;
      pendingOperations.current.set(requestId, { resolve, reject });
      try {
        bridge[method](requestId);
      } catch (error) {
        pendingOperations.current.delete(requestId);
        reject(error instanceof Error ? error : new Error(String(error)));
      }
    });

  const createInvitation = async () => {
    if (!bridge || !selectedEvent) {
      return;
    }
    const eventId = selectedEvent.id;
    await run(
      "Building invitation",
      () => invoke<MailResult>((callback) => bridge.buildInvitation(eventId, callback)),
      (result) => {
        if (!result.ok || !result.invitation) {
          setBanner({ kind: "error", text: result.error ?? "Could not build the invitation." });
          return;
        }
        setPreview({ invitation: result.invitation, allowQueue: true, eventId });
      },
    );
  };

  const previewOutbox = async (entryId: string) => {
    if (!bridge) {
      return;
    }
    await run(
      "Loading invitation",
      () => invoke<PreviewResult>((callback) => bridge.previewOutbox(entryId, callback)),
      (result) => {
        if (!result.ok || !result.invitation) {
          setBanner({ kind: "error", text: result.error ?? "Could not load the invitation." });
          return;
        }
        setPreview({
          invitation: result.invitation,
          allowQueue: false,
          status: result.status,
          error: result.error,
        });
      },
    );
  };

  const queueInvitation = async () => {
    if (!bridge || !preview?.eventId) {
      return;
    }
    const eventId = preview.eventId;
    await run(
      "Queueing invitation",
      () => invoke<MailResult>((callback) => bridge.queueInvitation(eventId, callback)),
      async (result) => {
        if (!result.ok) {
          setBanner({ kind: "error", text: result.error ?? "Could not queue the invitation." });
          return;
        }
        setPreview(null);
        setBanner({ kind: "info", text: "Invitation queued in the local outbox." });
        await load();
      },
    );
  };

  const copyPreview = async () => {
    if (!bridge || !preview) {
      return;
    }
    const text = preview.invitation.ics;
    await run(
      "Copying .ics",
      () => invoke<MailResult>((callback) => bridge.copyText(text, callback)),
      (result) => {
        if (!result.ok) {
          setBanner({ kind: "error", text: result.error ?? "Could not copy the .ics." });
          return;
        }
        setBanner({ kind: "info", text: "Invitation copied to the clipboard." });
      },
    );
  };

  const savePreview = async () => {
    if (!bridge || !preview) {
      return;
    }
    const text = preview.invitation.ics;
    const name = safeFileName(preview.invitation.eventTitle);
    await run(
      "Saving .ics",
      () => invoke<MailResult>((callback) => bridge.saveText(text, name, callback)),
      (result) => {
        if (!result.ok) {
          setBanner({ kind: "error", text: result.error ?? "Could not save the .ics." });
          return;
        }
        if (!result.cancelled) {
          setBanner({ kind: "info", text: "Invitation saved." });
        }
      },
    );
  };

  const confirmDeleteOutbox = async () => {
    if (!bridge || !deleteTarget) {
      return;
    }
    const entry = deleteTarget;
    await run(
      "Deleting invitation",
      () => invoke<MailResult>((callback) => bridge.deleteOutbox(entry.id, callback)),
      async (result) => {
        setDeleteTarget(null);
        if (!result.ok) {
          setBanner({ kind: "error", text: result.error ?? "Could not delete the invitation." });
          return;
        }
        setBanner({ kind: "info", text: "Invitation removed from the outbox." });
        if (selectedOutboxId === entry.id) {
          setSelectedOutboxId(null);
        }
        await load();
      },
    );
  };

  const sendQueued = async () => {
    if (!bridge) {
      return;
    }
    await run(
      "Sending queued invitations",
      () => runEwsOperation("sendQueued"),
      async (result) => {
        if (!result.ok) {
          setBanner({ kind: "error", text: result.error ?? "EWS send failed." });
          return;
        }
        setBanner({
          kind: "info",
          text: `EWS send finished: ${result.sent ?? 0} sent, ${result.failed ?? 0} failed.`,
        });
        await load();
      },
    );
  };

  const syncCalendar = async () => {
    if (!bridge) {
      return;
    }
    await run(
      "Importing Exchange calendar",
      () => runEwsOperation("syncCalendar"),
      async (result) => {
        if (!result.ok) {
          setBanner({ kind: "error", text: result.error ?? "Exchange calendar sync failed." });
          return;
        }
        setBanner({
          kind: "info",
          text: `Exchange sync: ${result.imported ?? 0} imported, ${result.updated ?? 0} updated, ${
            result.removed ?? 0
          } removed, ${result.skipped ?? 0} skipped, ${result.conflicts ?? 0} conflict(s).`,
        });
        await load();
      },
    );
  };

  if (!bridge) {
    return (
      <div className="plugin-root">
        <div className="plugin-banner plugin-banner-info">Connecting to the Mail bridge…</div>
        {banner ? <div className={`plugin-banner plugin-banner-${banner.kind}`}>{banner.text}</div> : null}
      </div>
    );
  }

  return (
    <div className="plugin-root mail-page">
      <header className="plugin-header">
        <div>
          <h1>Mail</h1>
          <p>
            Exchange mailbox, calendar invitations and the local invitation outbox. EWS actions use
            the credentials from Settings → Mail.
          </p>
        </div>
        {view === "invitations" ? (
          <div className="plugin-header-actions">
            <button
              className="btn"
              type="button"
              disabled={busy !== null}
              onClick={() => void syncCalendar()}
            >
              {busy === "Importing Exchange calendar" ? "Syncing…" : "Sync Exchange calendar"}
            </button>
            <button
              className="btn"
              type="button"
              disabled={busy !== null}
              onClick={() => void sendQueued()}
            >
              {busy === "Sending queued invitations" ? "Sending…" : "Send queued via EWS"}
            </button>
            <button
              className="btn btn-ghost"
              type="button"
              disabled={busy !== null}
              onClick={() => void load()}
            >
              Refresh
            </button>
          </div>
        ) : null}
      </header>

      <div className="plugin-tabs" role="tablist" aria-label="Mail sections">
        <button
          type="button"
          role="tab"
          aria-selected={view === "mailbox"}
          className={`plugin-tab${view === "mailbox" ? " selected" : ""}`}
          onClick={() => setView("mailbox")}
        >
          Mailbox
        </button>
        <button
          type="button"
          role="tab"
          aria-selected={view === "invitations"}
          className={`plugin-tab${view === "invitations" ? " selected" : ""}`}
          onClick={() => setView("invitations")}
        >
          Invitations & outbox
        </button>
      </div>

      {view === "mailbox" ? (
        <MailboxPanel bridge={bridge} />
      ) : (
        <>
          {banner ? (
            <div className={`plugin-banner plugin-banner-${banner.kind}`}>{banner.text}</div>
          ) : null}

          <div className="plugin-grid">
        <section className="panel">
          <div className="panel-head">
            <h2>Calendar events</h2>
            <span className="panel-count">{state?.events.length ?? 0}</span>
          </div>
          {state?.organizerConfigured === false ? (
            <div className="plugin-banner plugin-banner-info">
              Set the organizer email in Settings → Mail before creating invitations.
            </div>
          ) : null}
          {state == null ? (
            <div className="empty">Loading events…</div>
          ) : state.events.length === 0 ? (
            <div className="empty">No calendar events yet. Create one in the Calendar rail mode.</div>
          ) : (
            <div className="list" role="listbox" aria-label="Calendar events">
              {state.events.map((event) => (
                <button
                  key={event.id}
                  className={`list-item${selectedEventId === event.id ? " selected" : ""}`}
                  type="button"
                  role="option"
                  aria-selected={selectedEventId === event.id}
                  onClick={() => setSelectedEventId(event.id)}
                  onDoubleClick={() => void createInvitation()}
                >
                  <span className="list-item-title">{event.title || "Untitled event"}</span>
                  <span className="list-item-meta">
                    {formatTime(event.start)} · {kindLabel(event.kind)}
                  </span>
                </button>
              ))}
            </div>
          )}
          <div className="panel-foot">
            <button
              className="btn btn-primary"
              type="button"
              disabled={!selectedEvent || busy !== null}
              onClick={() => void createInvitation()}
            >
              Create invitation
            </button>
          </div>
        </section>

        <section className="panel">
          <div className="panel-head">
            <h2>Local outbox</h2>
            <span className="panel-count">{state?.outbox.length ?? 0}</span>
          </div>
          {state == null ? (
            <div className="empty">Loading outbox…</div>
          ) : state.outbox.length === 0 ? (
            <div className="empty">No queued invitations yet.</div>
          ) : (
            <div className="list" role="listbox" aria-label="Queued invitations">
              {state.outbox.map((entry) => (
                <div
                  key={entry.id}
                  className={`list-item${selectedOutboxId === entry.id ? " selected" : ""}`}
                  role="option"
                  aria-selected={selectedOutboxId === entry.id}
                  tabIndex={0}
                  onClick={() => setSelectedOutboxId(entry.id)}
                  onKeyDown={(keyboard) => {
                    if (keyboard.key === "Enter" || keyboard.key === " ") {
                      setSelectedOutboxId(entry.id);
                    }
                  }}
                >
                  <span className="list-item-title">{entry.subject || "Untitled invitation"}</span>
                  <span className={statusClass(entry.status)}>{entry.status}</span>
                  <span className="list-item-meta">
                    To {entry.recipientCount} recipient(s)
                    {entry.eventTitle ? ` · ${entry.eventTitle}` : ""}
                  </span>
                  {entry.error ? <span className="list-item-error">{entry.error}</span> : null}
                  <div className="panel-actions">
                    <button
                      className="btn btn-small"
                      type="button"
                      disabled={busy !== null}
                      onClick={(event) => {
                        event.stopPropagation();
                        setSelectedOutboxId(entry.id);
                        void previewOutbox(entry.id);
                      }}
                    >
                      Preview
                    </button>
                    <button
                      className="btn btn-small btn-danger"
                      type="button"
                      disabled={busy !== null}
                      onClick={(event) => {
                        event.stopPropagation();
                        setSelectedOutboxId(entry.id);
                        setDeleteTarget(entry);
                      }}
                    >
                      Delete
                    </button>
                  </div>
                </div>
              ))}
            </div>
          )}
          <div className="panel-foot">
            <button
              className="btn"
              type="button"
              disabled={!selectedOutbox || busy !== null}
              onClick={() => selectedOutbox && void previewOutbox(selectedOutbox.id)}
            >
              Preview selected
            </button>
          </div>
        </section>
      </div>

      {preview ? (
        <Modal
          title="Calendar invitation"
          subtitle={
            preview.status ? `Outbox status: ${preview.status}` : "Generated from the selected event"
          }
          wide
          onClose={() => setPreview(null)}
          footer={
            <>
              <button className="btn" type="button" disabled={busy !== null} onClick={() => void copyPreview()}>
                Copy .ics
              </button>
              <button className="btn" type="button" disabled={busy !== null} onClick={() => void savePreview()}>
                Save .ics…
              </button>
              {preview.allowQueue ? (
                <button
                  className="btn btn-primary"
                  type="button"
                  disabled={busy !== null || !preview.eventId}
                  onClick={() => void queueInvitation()}
                >
                  Queue invitation
                </button>
              ) : null}
              <button className="btn btn-ghost" type="button" onClick={() => setPreview(null)}>
                Close
              </button>
            </>
          }
        >
          {preview.error ? (
            <div className="plugin-banner plugin-banner-error">{preview.error}</div>
          ) : null}
          <div className="mail-recipients">
            To:{" "}
            {preview.invitation.recipients
              .map((recipient) =>
                recipient.name
                  ? `${recipient.name} <${recipient.email}>`
                  : recipient.email,
              )
              .join(", ") || "—"}
          </div>
          <div className="form-grid">
            <label className="field field-full">
              <span>Subject</span>
              <input type="text" readOnly value={preview.invitation.subject} />
            </label>
            <label className="field field-full">
              <span>Message</span>
              <textarea readOnly value={preview.invitation.body} />
            </label>
          </div>
          <div className="section-title">iCalendar attachment</div>
          <pre className="ics-preview">{preview.invitation.ics}</pre>
        </Modal>
      ) : null}

          {deleteTarget ? (
            <Modal
              title="Delete invitation"
              onClose={() => setDeleteTarget(null)}
              footer={
                <>
                  <button
                    className="btn btn-ghost"
                    type="button"
                    onClick={() => setDeleteTarget(null)}
                  >
                    Cancel
                  </button>
                  <button
                    className="btn btn-danger"
                    type="button"
                    disabled={busy !== null}
                    onClick={() => void confirmDeleteOutbox()}
                  >
                    Delete
                  </button>
                </>
              }
            >
              <p className="modal-body-text">
                Remove “{deleteTarget.subject || "this invitation"}” from the local outbox?
              </p>
            </Modal>
          ) : null}
        </>
      )}

      {busy ? (
        <div className="plugin-busy-overlay" role="status" aria-live="polite" aria-busy="true">
          <div className="plugin-loading">
            <span className="plugin-spinner" aria-hidden="true" />
            {busy}…
          </div>
        </div>
      ) : null}
    </div>
  );
}

const root = document.getElementById("root");
if (root) {
  createRoot(root).render(<MailPage />);
}
