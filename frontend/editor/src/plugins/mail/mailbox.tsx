import DOMPurify from "dompurify";
import { useCallback, useEffect, useMemo, useRef, useState } from "react";
import { Modal } from "../modal";
import { parseJson } from "../webChannel";

type MailFolder = "inbox" | "sent" | "drafts" | "deleted";
type MailRecipient = { name: string; email: string };
type MailAttachment = {
  id: string;
  name: string;
  contentType: string;
  size: number;
  inline: boolean;
};
type MailSummary = {
  id: string;
  subject: string;
  senderName: string;
  senderEmail: string;
  displayTo: string;
  to: MailRecipient[];
  dateReceived: string;
  isRead: boolean;
  hasAttachments: boolean;
};
type MailDetail = {
  message: MailSummary;
  cc: MailRecipient[];
  bcc: MailRecipient[];
  body: string;
  bodyType: string;
  attachments: MailAttachment[];
};
type MailListResult = {
  ok: boolean;
  error?: string;
  folder?: string;
  offset?: number;
  hasMore?: boolean;
  messages?: MailSummary[];
};
type MailDetailResult = MailDetail & { ok: boolean; error?: string };
type AsyncResult = {
  ok: boolean;
  error?: string;
  cancelled?: boolean;
  path?: string;
  name?: string;
  size?: number;
};
type ComposeMode = "new" | "reply" | "replyAll" | "forward";
type ComposeState = {
  mode: ComposeMode;
  to: string;
  cc: string;
  bcc: string;
  subject: string;
  body: string;
};
type Banner = { kind: "info" | "error"; text: string };

type MailboxBridge = {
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

const PAGE_SIZE = 30;

const folderLabels: Record<MailFolder, string> = {
  inbox: "Inbox",
  sent: "Sent",
  drafts: "Drafts",
  deleted: "Deleted Items",
};

function errorText(error: unknown): string {
  return error instanceof Error ? error.message : String(error);
}

function recipientText(recipient: MailRecipient): string {
  if (recipient.name && recipient.email) {
    return `${recipient.name} <${recipient.email}>`;
  }
  return recipient.email || recipient.name || "";
}

function recipientsText(recipients: MailRecipient[]): string {
  return recipients.map(recipientText).filter(Boolean).join(", ");
}

function formatMailDate(value: string, short = false): string {
  if (!value) {
    return "";
  }
  const date = new Date(value);
  if (Number.isNaN(date.getTime())) {
    return value;
  }
  if (short) {
    const options: Intl.DateTimeFormatOptions = { month: "short", day: "numeric" };
    if (date.getFullYear() !== new Date().getFullYear()) {
      options.year = "numeric";
    }
    return date.toLocaleDateString(undefined, options);
  }
  return date.toLocaleString(undefined, {
    year: "numeric",
    month: "short",
    day: "numeric",
    hour: "2-digit",
    minute: "2-digit",
  });
}

function formatSize(size: number): string {
  if (size < 1024) {
    return `${size} B`;
  }
  if (size < 1024 * 1024) {
    return `${(size / 1024).toFixed(1)} KB`;
  }
  return `${(size / (1024 * 1024)).toFixed(1)} MB`;
}

function plainBody(detail: MailDetail): string {
  if (detail.bodyType !== "html") {
    return detail.body;
  }
  try {
    const doc = new DOMParser().parseFromString(detail.body, "text/html");
    const text = doc.body.innerText || doc.body.textContent || "";
    return text.replace(/\n{3,}/g, "\n\n").trim();
  } catch {
    return detail.body;
  }
}

function withReplyPrefix(subject: string): string {
  return /^re:\s*/i.test(subject) ? subject : `Re: ${subject}`;
}

function withForwardPrefix(subject: string): string {
  return /^(fwd?|fw):\s*/i.test(subject) ? subject : `Fwd: ${subject}`;
}

function uniqueByEmail(recipients: MailRecipient[]): MailRecipient[] {
  const seen = new Set<string>();
  const result: MailRecipient[] = [];
  for (const recipient of recipients) {
    const key = recipient.email.trim().toLowerCase();
    if (!key || seen.has(key)) {
      continue;
    }
    seen.add(key);
    result.push(recipient);
  }
  return result;
}

function useMailboxBridge(bridge: MailboxBridge) {
  const pending = useRef(new Map<string, { resolve: (value: unknown) => void; reject: (error: Error) => void }>());
  const sequence = useRef(0);

  useEffect(() => {
    const handler = (requestId: string, resultJson: string) => {
      const operation = pending.current.get(requestId);
      if (!operation) {
        return;
      }
      pending.current.delete(requestId);
      try {
        operation.resolve(parseJson<unknown>(resultJson));
      } catch (error) {
        operation.reject(error instanceof Error ? error : new Error(String(error)));
      }
    };
    bridge.operationFinished.connect(handler);
    return () => bridge.operationFinished.disconnect(handler);
  }, [bridge]);

  const run = useCallback(
    <T,>(prefix: string, start: (requestId: string) => void): Promise<T> =>
      new Promise<T>((resolve, reject) => {
        const requestId = `${prefix}-${Date.now()}-${++sequence.current}`;
        pending.current.set(requestId, {
          resolve: (value) => resolve(value as T),
          reject,
        });
        try {
          start(requestId);
        } catch (error) {
          pending.current.delete(requestId);
          reject(error instanceof Error ? error : new Error(String(error)));
        }
      }),
    [],
  );

  return run;
}

export function MailboxPanel({ bridge }: { bridge: MailboxBridge }) {
  const [folder, setFolder] = useState<MailFolder>("inbox");
  const [messages, setMessages] = useState<MailSummary[]>([]);
  const [hasMore, setHasMore] = useState(false);
  const [selectedId, setSelectedId] = useState<string | null>(null);
  const [detail, setDetail] = useState<MailDetail | null>(null);
  const [compose, setCompose] = useState<ComposeState | null>(null);
  const [deleteTarget, setDeleteTarget] = useState<MailSummary | null>(null);
  const [banner, setBanner] = useState<Banner | null>(null);
  const [busy, setBusy] = useState<string | null>(null);
  const listGeneration = useRef(0);
  const runOperation = useMailboxBridge(bridge);

  const loadList = useCallback(
    async (targetFolder: MailFolder, append = false, offset = 0) => {
      const generation = ++listGeneration.current;
      setBusy(append ? "Loading more messages" : "Loading mailbox");
      if (!append) {
        setDetail(null);
        setSelectedId(null);
      }
      try {
        const result = await runOperation<MailListResult>("list", (requestId) =>
          bridge.listMessages(targetFolder, offset, PAGE_SIZE, requestId),
        );
        if (generation !== listGeneration.current) {
          return;
        }
        if (!result.ok) {
          setBanner({ kind: "error", text: result.error ?? "Could not load the mailbox." });
          if (!append) {
            setMessages([]);
            setHasMore(false);
          }
          return;
        }
        const next = result.messages ?? [];
        setMessages((previous) => (append ? [...previous, ...next] : next));
        setHasMore(Boolean(result.hasMore));
      } catch (error) {
        if (generation === listGeneration.current) {
          setBanner({ kind: "error", text: errorText(error) });
        }
      } finally {
        if (generation === listGeneration.current) {
          setBusy(null);
        }
      }
    },
    [bridge, runOperation],
  );

  useEffect(() => {
    void loadList("inbox", false, 0);
  }, [loadList]);

  const changeFolder = (next: MailFolder) => {
    setFolder(next);
    setBanner(null);
    setMessages([]);
    setHasMore(false);
    void loadList(next, false, 0);
  };

  const selectMessage = async (message: MailSummary) => {
    setSelectedId(message.id);
    setDetail(null);
    setBanner(null);
    setBusy("Opening message");
    try {
      const result = await runOperation<MailDetailResult>("open", (requestId) =>
        bridge.getMessage(message.id, requestId),
      );
      if (!result.ok) {
        setBanner({ kind: "error", text: result.error ?? "Could not open the message." });
        return;
      }
      setDetail(result);
      setMessages((previous) =>
        previous.map((item) => (item.id === message.id ? { ...item, isRead: true } : item)),
      );
    } catch (error) {
      setBanner({ kind: "error", text: errorText(error) });
    } finally {
      setBusy(null);
    }
  };

  const openCompose = (mode: ComposeMode) => {
    if (mode === "new") {
      setCompose({ mode, to: "", cc: "", bcc: "", subject: "", body: "" });
      return;
    }
    if (detail == null) {
      return;
    }
    const sender = detail.message.senderName || detail.message.senderEmail;
    const senderAddress = detail.message.senderEmail;
    const originalDate = formatMailDate(detail.message.dateReceived);
    const originalSubject = detail.message.subject || "";
    const originalBody = plainBody(detail);
    if (mode === "forward") {
      setCompose({
        mode,
        to: "",
        cc: "",
        bcc: "",
        subject: withForwardPrefix(originalSubject),
        body: `\n\n---------- Forwarded message ----------\nFrom: ${recipientText(
          { name: detail.message.senderName, email: detail.message.senderEmail },
        )}\nDate: ${originalDate}\nSubject: ${originalSubject}\n\n${originalBody}`,
      });
      return;
    }
    const ccRecipients =
      mode === "replyAll"
        ? uniqueByEmail(
            [...detail.message.to, ...detail.cc].filter(
              (recipient) => recipient.email.toLowerCase() !== senderAddress.toLowerCase(),
            ),
          )
        : [];
    setCompose({
      mode,
      to: senderAddress,
      cc: recipientsText(ccRecipients),
      bcc: "",
      subject: withReplyPrefix(originalSubject),
      body: `\n\nOn ${originalDate}, ${sender} wrote:\n${originalBody
        .split("\n")
        .map((line) => `> ${line}`)
        .join("\n")}`,
    });
  };

  const sendCompose = async () => {
    if (compose == null) {
      return;
    }
    setBusy("Sending message");
    setBanner(null);
    try {
      const result = await runOperation<AsyncResult>("send", (requestId) =>
        bridge.sendMessage(
          JSON.stringify({
            to: compose.to,
            cc: compose.cc,
            bcc: compose.bcc,
            subject: compose.subject,
            body: compose.body,
          }),
          requestId,
        ),
      );
      if (!result.ok) {
        setBanner({ kind: "error", text: result.error ?? "The message could not be sent." });
        return;
      }
      setCompose(null);
      setBanner({ kind: "info", text: "Message sent." });
      if (folder === "sent") {
        await loadList("sent", false, 0);
      }
    } catch (error) {
      setBanner({ kind: "error", text: errorText(error) });
    } finally {
      setBusy(null);
    }
  };

  const confirmDelete = async () => {
    if (deleteTarget == null) {
      return;
    }
    setBusy("Deleting message");
    setBanner(null);
    try {
      const result = await runOperation<AsyncResult>("delete", (requestId) =>
        bridge.deleteMessage(deleteTarget.id, requestId),
      );
      if (!result.ok) {
        setBanner({ kind: "error", text: result.error ?? "Could not delete the message." });
        return;
      }
      setMessages((previous) => previous.filter((item) => item.id !== deleteTarget.id));
      if (selectedId === deleteTarget.id) {
        setSelectedId(null);
        setDetail(null);
      }
      setDeleteTarget(null);
      setBanner({ kind: "info", text: "Message moved to Deleted Items." });
    } catch (error) {
      setBanner({ kind: "error", text: errorText(error) });
    } finally {
      setBusy(null);
    }
  };

  const saveAttachment = async (attachment: MailAttachment) => {
    setBusy("Saving attachment");
    setBanner(null);
    try {
      const result = await runOperation<AsyncResult>("attachment", (requestId) =>
        bridge.saveAttachment(attachment.id, attachment.name, requestId),
      );
      if (!result.ok) {
        setBanner({ kind: "error", text: result.error ?? "Could not save the attachment." });
        return;
      }
      if (!result.cancelled) {
        setBanner({ kind: "info", text: `Saved ${result.name ?? attachment.name}.` });
      }
    } catch (error) {
      setBanner({ kind: "error", text: errorText(error) });
    } finally {
      setBusy(null);
    }
  };

  const handleBodyClick = (event: React.MouseEvent<HTMLDivElement>) => {
    const target = (event.target as HTMLElement).closest("a");
    if (!target) {
      return;
    }
    const href = target.getAttribute("href");
    if (!href) {
      return;
    }
    event.preventDefault();
    bridge.openExternal(href, (json) => {
      try {
        const result = parseJson<AsyncResult>(json);
        if (!result.ok) {
          setBanner({ kind: "error", text: result.error ?? "Could not open the link." });
        }
      } catch (error) {
        setBanner({ kind: "error", text: errorText(error) });
      }
    });
  };

  const sanitizedBody = useMemo(
    () =>
      detail && detail.bodyType === "html"
        ? DOMPurify.sanitize(detail.body, { ADD_ATTR: ["target"] })
        : "",
    [detail],
  );

  const messageHeading = (message: MailSummary) =>
    message.senderName || message.senderEmail || "(unknown sender)";
  const sentRecipients = (message: MailSummary) => {
    const recipients = recipientsText(message.to);
    if (recipients) {
      return `To: ${recipients}`;
    }
    return message.displayTo ? `To: ${message.displayTo}` : "No recipients";
  };
  const selectedMessage = messages.find((message) => message.id === selectedId) ?? detail?.message;

  return (
    <div className="mailbox-panel">
      {banner ? <div className={`plugin-banner plugin-banner-${banner.kind}`}>{banner.text}</div> : null}

      <div className="mailbox-toolbar">
        <div>
          <h2>{folderLabels[folder]}</h2>
          <span className="hint">{messages.length} message(s) loaded</span>
        </div>
        <div className="plugin-header-actions">
          <button
            className="btn btn-primary"
            type="button"
            disabled={busy !== null}
            onClick={() => openCompose("new")}
          >
            New message
          </button>
          <button
            className="btn btn-ghost"
            type="button"
            disabled={busy !== null}
            onClick={() => void loadList(folder, false, 0)}
          >
            Refresh
          </button>
        </div>
      </div>

      <div className="mailbox-layout">
        <nav className="panel mail-folders" aria-label="Mail folders">
          {(Object.keys(folderLabels) as MailFolder[]).map((key) => (
            <button
              key={key}
              type="button"
              className={`mail-folder${folder === key ? " selected" : ""}`}
              disabled={busy !== null}
              onClick={() => changeFolder(key)}
            >
              {folderLabels[key]}
            </button>
          ))}
        </nav>

        <section className="panel mail-list-panel" aria-label={`${folderLabels[folder]} messages`}>
          <div className="panel-head">
            <h2>{folderLabels[folder]}</h2>
            <span className="panel-count">{messages.length}</span>
          </div>
          <div className="mail-list">
            {messages.length === 0 ? (
              <div className="empty">{busy ? "Loading messages…" : "No messages in this folder."}</div>
            ) : (
              messages.map((message) => (
                <button
                  key={message.id}
                  type="button"
                  className={`mail-message${message.isRead ? "" : " unread"}${
                    selectedId === message.id ? " selected" : ""
                  }`}
                  onClick={() => void selectMessage(message)}
                >
                  <span className="mail-message-top">
                    <span className="mail-message-sender">
                      {folder === "sent" || folder === "drafts"
                        ? sentRecipients(message)
                        : messageHeading(message)}
                    </span>
                    <span className="mail-message-date">
                      {formatMailDate(message.dateReceived, true)}
                    </span>
                  </span>
                  <span className="mail-message-subject">
                    {message.hasAttachments ? <span aria-label="Has attachments">📎 </span> : null}
                    {message.subject || "(no subject)"}
                  </span>
                  <span className="mail-message-meta">
                    {message.isRead ? "Read" : "Unread"} · {message.senderEmail}
                  </span>
                </button>
              ))
            )}
          </div>
          {hasMore ? (
            <div className="panel-foot">
              <button
                className="btn"
                type="button"
                disabled={busy !== null}
                onClick={() => void loadList(folder, true, messages.length)}
              >
                Load more
              </button>
            </div>
          ) : null}
        </section>

        <section className="panel mail-reader" aria-label="Message reader">
          {detail == null ? (
            <div className="empty">
              {selectedMessage ? "Loading message…" : "Select a message to read."}
            </div>
          ) : (
            <>
              <div className="mail-reader-head">
                <div>
                  <h2>{detail.message.subject || "(no subject)"}</h2>
                  <span className="mail-message-date">{formatMailDate(detail.message.dateReceived)}</span>
                </div>
                <div className="plugin-header-actions">
                  <button
                    className="btn btn-small"
                    type="button"
                    disabled={busy !== null}
                    onClick={() => openCompose("reply")}
                  >
                    Reply
                  </button>
                  <button
                    className="btn btn-small"
                    type="button"
                    disabled={busy !== null}
                    onClick={() => openCompose("replyAll")}
                  >
                    Reply all
                  </button>
                  <button
                    className="btn btn-small"
                    type="button"
                    disabled={busy !== null}
                    onClick={() => openCompose("forward")}
                  >
                    Forward
                  </button>
                  {folder !== "deleted" ? (
                    <button
                      className="btn btn-small btn-danger"
                      type="button"
                      disabled={busy !== null}
                      onClick={() => setDeleteTarget(detail.message)}
                    >
                      Delete
                    </button>
                  ) : null}
                </div>
              </div>
              <div className="mail-meta">
                <div>
                  <strong>From:</strong>{" "}
                  {recipientText({
                    name: detail.message.senderName,
                    email: detail.message.senderEmail,
                  }) || "(unknown)"}
                </div>
                <div>
                  <strong>To:</strong> {recipientsText(detail.message.to) || "(none)"}
                </div>
                {detail.cc.length > 0 ? (
                  <div>
                    <strong>Cc:</strong> {recipientsText(detail.cc)}
                  </div>
                ) : null}
                {detail.bcc.length > 0 ? (
                  <div>
                    <strong>Bcc:</strong> {recipientsText(detail.bcc)}
                  </div>
                ) : null}
              </div>
              {detail.bodyType === "html" ? (
                <div
                  className="mail-body mail-body-html"
                  onClick={handleBodyClick}
                  dangerouslySetInnerHTML={{ __html: sanitizedBody }}
                />
              ) : (
                <pre className="mail-body mail-body-text">{detail.body}</pre>
              )}
              {detail.attachments.length > 0 ? (
                <div className="mail-attachments">
                  <div className="section-title">Attachments</div>
                  {detail.attachments.map((attachment) => (
                    <div className="mail-attachment" key={attachment.id}>
                      <span>
                        {attachment.name || "Attachment"} · {formatSize(attachment.size)}
                      </span>
                      <button
                        className="btn btn-small"
                        type="button"
                        disabled={busy !== null}
                        onClick={() => void saveAttachment(attachment)}
                      >
                        Save
                      </button>
                    </div>
                  ))}
                </div>
              ) : null}
            </>
          )}
        </section>
      </div>

      {compose ? (
        <Modal
          title={
            compose.mode === "new"
              ? "New message"
              : compose.mode === "forward"
                ? "Forward message"
                : compose.mode === "replyAll"
                  ? "Reply all"
                  : "Reply"
          }
          subtitle="Plain-text message sent through Exchange."
          wide
          onClose={() => setCompose(null)}
          footer={
            <>
              <button className="btn btn-ghost" type="button" onClick={() => setCompose(null)}>
                Cancel
              </button>
              <button
                className="btn btn-primary"
                type="button"
                disabled={busy !== null}
                onClick={() => void sendCompose()}
              >
                Send
              </button>
            </>
          }
        >
          <div className="form-grid">
            <label className="field field-full">
              <span>To</span>
              <input
                type="text"
                placeholder="Name <email>, another@example.com"
                value={compose.to}
                onChange={(event) => setCompose({ ...compose, to: event.target.value })}
              />
            </label>
            <label className="field field-full">
              <span>Cc</span>
              <input
                type="text"
                value={compose.cc}
                onChange={(event) => setCompose({ ...compose, cc: event.target.value })}
              />
            </label>
            <label className="field field-full">
              <span>Bcc</span>
              <input
                type="text"
                value={compose.bcc}
                onChange={(event) => setCompose({ ...compose, bcc: event.target.value })}
              />
            </label>
            <label className="field field-full">
              <span>Subject</span>
              <input
                type="text"
                value={compose.subject}
                onChange={(event) => setCompose({ ...compose, subject: event.target.value })}
              />
            </label>
            <label className="field field-full">
              <span>Message</span>
              <textarea
                className="mail-compose-body"
                value={compose.body}
                onChange={(event) => setCompose({ ...compose, body: event.target.value })}
              />
            </label>
          </div>
        </Modal>
      ) : null}

      {deleteTarget ? (
        <Modal
          title="Delete message"
          onClose={() => setDeleteTarget(null)}
          footer={
            <>
              <button className="btn btn-ghost" type="button" onClick={() => setDeleteTarget(null)}>
                Cancel
              </button>
              <button
                className="btn btn-danger"
                type="button"
                disabled={busy !== null}
                onClick={() => void confirmDelete()}
              >
                Move to Deleted Items
              </button>
            </>
          }
        >
          <p className="modal-body-text">
            Move “{deleteTarget.subject || "(no subject)"}” to Deleted Items?
          </p>
        </Modal>
      ) : null}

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
