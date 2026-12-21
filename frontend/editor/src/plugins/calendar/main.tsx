import { useCallback, useEffect, useMemo, useRef, useState } from "react";
import { createRoot } from "react-dom/client";
import { createViewMonthGrid } from "@schedule-x/calendar";
import { createEventsServicePlugin } from "@schedule-x/events-service";
import { ScheduleXCalendar, useCalendarApp } from "@schedule-x/react";
import "temporal-polyfill/global";
import type {} from "temporal-polyfill/types/global";
import "@schedule-x/theme-default/dist/index.css";
import { Modal } from "../modal";
import { getWebChannelObject, parseJson } from "../webChannel";
import "../plugin-ui.css";

type Occurrence = {
  documentId: string;
  occurrenceStart: string;
  start: string;
  end: string;
  title: string;
  kind: string;
  allDay: boolean;
  isRecurring: boolean;
  participants: string;
};

type CalendarDay = {
  date: string;
  inMonth: boolean;
  isToday: boolean;
  occurrences: Occurrence[];
};

type ContactKind = "clients" | "colleagues" | "groups";

type ContactDocument = {
  schema_version?: number;
  name: string;
  email?: string;
  phone?: string;
  city?: string;
  country?: string;
  timezone?: string;
  birthday?: string;
  notes?: string;
  active?: boolean;
  member_ids?: string[];
};

type ContactDoc = {
  id: string;
  version: number;
  document: ContactDocument;
};

type CalendarState = {
  ok: boolean;
  error?: string;
  timezone: string;
  month: string;
  monthLabel: string;
  today: string;
  selectedDate: string;
  kindFilter: string;
  days: CalendarDay[];
  clients: ContactDoc[];
  colleagues: ContactDoc[];
  groups: ContactDoc[];
  summary: string;
};

type CalendarResult = {
  ok: boolean;
  error?: string;
  id?: string;
  event?: EventDocument;
  allowRecurrence?: boolean;
};

type EventDocument = {
  schema_version?: number;
  title: string;
  description: string;
  kind: string;
  start: string;
  end: string;
  timezone: string;
  all_day: boolean;
  recurrence: {
    frequency: string;
    interval: number;
    weekdays: number[];
    until: string;
    exclusions: string[];
  };
  participants: { type: string; id: string }[];
};

type CalendarBridge = {
  getState(callback: (json: string) => void): void;
  setMonth(year: number, month: number, callback: (json: string) => void): void;
  selectDate(date: string, callback: (json: string) => void): void;
  setKindFilter(filter: string, callback: (json: string) => void): void;
  goToToday(callback: (json: string) => void): void;
  newEvent(callback: (json: string) => void): void;
  getEventForEdit(
    id: string,
    occurrenceStart: string,
    scope: string,
    callback: (json: string) => void,
  ): void;
  createEvent(eventJson: string, callback: (json: string) => void): void;
  updateEvent(
    id: string,
    eventJson: string,
    scope: string,
    occurrenceStart: string,
    callback: (json: string) => void,
  ): void;
  deleteEvent(
    id: string,
    scope: string,
    occurrenceStart: string,
    callback: (json: string) => void,
  ): void;
  createClient(json: string, callback: (json: string) => void): void;
  updateClient(id: string, json: string, callback: (json: string) => void): void;
  deleteClient(id: string, callback: (json: string) => void): void;
  createColleague(json: string, callback: (json: string) => void): void;
  updateColleague(id: string, json: string, callback: (json: string) => void): void;
  deleteColleague(id: string, callback: (json: string) => void): void;
  createGroup(json: string, callback: (json: string) => void): void;
  updateGroup(id: string, json: string, callback: (json: string) => void): void;
  deleteGroup(id: string, callback: (json: string) => void): void;
};

type Banner = { kind: "info" | "error"; text: string };

type EditorState = {
  event: EventDocument;
  allowRecurrence: boolean;
  editingId?: string;
  scope: string;
  occurrenceStart: string;
};

type ScopePrompt = {
  action: "edit" | "delete";
  occurrence: Occurrence;
};

type DeleteTarget = {
  occurrence: Occurrence;
  scope: string;
};

type ContactEditorState = {
  kind: ContactKind;
  id?: string;
  document: ContactDocument;
};

type ContactDeleteTarget = {
  kind: ContactKind;
  id: string;
  name: string;
};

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

function occurrenceKey(occurrence: Occurrence): string {
  return `${occurrence.documentId}|${occurrence.occurrenceStart}`;
}

function scheduleEventId(occurrence: Occurrence): string {
  const safe = (value: string) => value.replace(/[^a-zA-Z0-9_-]/g, "_");
  return `${safe(occurrence.documentId)}-${safe(occurrence.occurrenceStart)}`;
}

function kindLabel(kind: string): string {
  return kind === "personal" ? "Personal" : "Work";
}

function timeLabel(occurrence: Occurrence): string {
  return occurrence.allDay ? "All day" : occurrence.start.slice(11, 16);
}

function longDate(date: string): string {
  const parsed = new Date(`${date}T00:00:00`);
  if (Number.isNaN(parsed.getTime())) {
    return date;
  }
  return parsed.toLocaleDateString(undefined, {
    weekday: "long",
    day: "numeric",
    month: "long",
    year: "numeric",
  });
}

function toDateTimeInput(value: string): string {
  return value.slice(0, 16);
}

function fromDateTimeInput(value: string): string {
  return value.length === 16 ? `${value}:00` : value;
}

function emptyContact(kind: ContactKind): ContactDocument {
  if (kind === "clients") {
    return {
      schema_version: 1,
      name: "",
      email: "",
      phone: "",
      city: "",
      country: "",
      timezone: "",
      birthday: "",
      notes: "",
      active: true,
    };
  }
  if (kind === "colleagues") {
    return { schema_version: 1, name: "", email: "", phone: "", notes: "" };
  }
  return { schema_version: 1, name: "", member_ids: [] };
}

function contactTitle(kind: ContactKind): string {
  if (kind === "clients") {
    return "client";
  }
  if (kind === "colleagues") {
    return "colleague";
  }
  return "group";
}

function contactMeta(kind: ContactKind, document: ContactDocument): string {
  if (kind === "clients") {
    return [document.email, document.phone, document.city].filter(Boolean).join(" · ");
  }
  if (kind === "colleagues") {
    return [document.email, document.phone].filter(Boolean).join(" · ");
  }
  return `${document.member_ids?.length ?? 0} member(s)`;
}

function EventEditor({
  event,
  allowRecurrence,
  clients,
  colleagues,
  groups,
  busy,
  onCancel,
  onSave,
}: {
  event: EventDocument;
  allowRecurrence: boolean;
  clients: ContactDoc[];
  colleagues: ContactDoc[];
  groups: ContactDoc[];
  busy: boolean;
  onCancel: () => void;
  onSave: (event: EventDocument) => void;
}) {
  const [draft, setDraft] = useState<EventDocument>(
    () => JSON.parse(JSON.stringify(event)) as EventDocument,
  );

  const update = (patch: Partial<EventDocument>) => setDraft((previous) => ({ ...previous, ...patch }));
  const updateRecurrence = (patch: Partial<EventDocument["recurrence"]>) =>
    setDraft((previous) => ({
      ...previous,
      recurrence: { ...previous.recurrence, ...patch },
    }));

  const hasParticipant = (type: string, id: string) =>
    draft.participants.some((participant) => participant.type === type && participant.id === id);

  const toggleParticipant = (type: string, id: string) =>
    setDraft((previous) => {
      const exists = previous.participants.some(
        (participant) => participant.type === type && participant.id === id,
      );
      return {
        ...previous,
        participants: exists
          ? previous.participants.filter(
              (participant) => !(participant.type === type && participant.id === id),
            )
          : [...previous.participants, { type, id }],
      };
    });

  const weekly = draft.recurrence.frequency === "weekly";
  const recurring = draft.recurrence.frequency !== "none";
  const recurrenceEditable = allowRecurrence;

  const save = () => {
    const normalized: EventDocument = JSON.parse(JSON.stringify(draft)) as EventDocument;
    if (normalized.recurrence.frequency === "weekly" && normalized.recurrence.weekdays.length === 0) {
      const date = new Date(normalized.start);
      if (!Number.isNaN(date.getTime())) {
        normalized.recurrence.weekdays = [date.getDay() === 0 ? 7 : date.getDay()];
      }
    }
    if (normalized.recurrence.until && normalized.recurrence.until < normalized.start.slice(0, 10)) {
      normalized.recurrence.until = normalized.start.slice(0, 10);
    }
    onSave(normalized);
  };

  const participantGroup = (
    title: string,
    type: string,
    contacts: ContactDoc[],
  ) => (
    <div className="field field-full">
      <span>{title}</span>
      {contacts.length === 0 ? (
        <span className="hint">No {title.toLowerCase()} yet. Add them from Contacts.</span>
      ) : (
        <div className="checkbox-row">
          {contacts.map((contact) => (
            <label key={contact.id}>
              <input
                type="checkbox"
                checked={hasParticipant(type, contact.id)}
                onChange={() => toggleParticipant(type, contact.id)}
              />
              {contact.document.name || contact.id}
            </label>
          ))}
        </div>
      )}
    </div>
  );

  return (
    <Modal
      title={draft.title ? "Edit calendar event" : "New calendar event"}
      subtitle={
        allowRecurrence
          ? "Recurring events can be edited for this occurrence, this and future, or the whole series."
          : "Recurrence cannot be changed when editing a single occurrence."
      }
      wide
      onClose={onCancel}
      footer={
        <>
          <button className="btn btn-ghost" type="button" onClick={onCancel}>
            Cancel
          </button>
          <button className="btn btn-primary" type="button" disabled={busy} onClick={save}>
            {busy ? "Saving…" : "Save event"}
          </button>
        </>
      }
    >
      <div className="form-grid">
        <label className="field field-full">
          <span>Title</span>
          <input type="text" value={draft.title} onChange={(event) => update({ title: event.target.value })} />
        </label>
        <label className="field field-full">
          <span>Description</span>
          <textarea
            value={draft.description}
            onChange={(event) => update({ description: event.target.value })}
          />
        </label>
        <label className="field">
          <span>Type</span>
          <select value={draft.kind} onChange={(event) => update({ kind: event.target.value })}>
            <option value="work">Work</option>
            <option value="personal">Personal</option>
          </select>
        </label>
        <label className="field">
          <span>Time zone</span>
          <input
            type="text"
            value={draft.timezone}
            onChange={(event) => update({ timezone: event.target.value })}
          />
        </label>
        <label className="field">
          <span>Start</span>
          <input
            type="datetime-local"
            value={toDateTimeInput(draft.start)}
            onChange={(event) => update({ start: fromDateTimeInput(event.target.value) })}
          />
        </label>
        <label className="field">
          <span>End</span>
          <input
            type="datetime-local"
            value={toDateTimeInput(draft.end)}
            onChange={(event) => update({ end: fromDateTimeInput(event.target.value) })}
          />
        </label>
        <div className="field field-full">
          <div className="checkbox-row">
            <label>
              <input
                type="checkbox"
                checked={draft.all_day}
                onChange={(event) => update({ all_day: event.target.checked })}
              />
              All day
            </label>
          </div>
        </div>

        <label className="field">
          <span>Repeat</span>
          <select
            value={draft.recurrence.frequency}
            disabled={!recurrenceEditable}
            onChange={(event) => {
              const frequency = event.target.value;
              if (frequency === "none") {
                updateRecurrence({ frequency, until: "", weekdays: [] });
              } else {
                updateRecurrence({ frequency });
              }
            }}
          >
            <option value="none">Does not repeat</option>
            <option value="daily">Daily</option>
            <option value="weekly">Weekly</option>
            <option value="monthly">Monthly</option>
            <option value="yearly">Yearly</option>
          </select>
        </label>
        <label className="field">
          <span>Every</span>
          <input
            type="number"
            min={1}
            max={99}
            value={draft.recurrence.interval}
            disabled={!recurrenceEditable || !recurring}
            onChange={(event) =>
              updateRecurrence({ interval: Math.max(1, Number(event.target.value) || 1) })
            }
          />
        </label>
        <div className="field field-full">
          <div className="weekday-grid">
            {[
              ["Mon", 1],
              ["Tue", 2],
              ["Wed", 3],
              ["Thu", 4],
              ["Fri", 5],
              ["Sat", 6],
              ["Sun", 7],
            ].map(([label, day]) => (
              <label key={day}>
                <input
                  type="checkbox"
                  checked={draft.recurrence.weekdays.includes(day as number)}
                  disabled={!recurrenceEditable || !weekly}
                  onChange={(event) =>
                    updateRecurrence({
                      weekdays: event.target.checked
                        ? [...draft.recurrence.weekdays, day as number].sort((left, right) => left - right)
                        : draft.recurrence.weekdays.filter((value) => value !== day),
                    })
                  }
                />
                {label}
              </label>
            ))}
          </div>
        </div>
        <div className="field field-full">
          <div className="checkbox-row">
            <label>
              <input
                type="checkbox"
                checked={draft.recurrence.until !== ""}
                disabled={!recurrenceEditable || !recurring}
                onChange={(event) =>
                  updateRecurrence({
                    until: event.target.checked ? draft.start.slice(0, 10) : "",
                  })
                }
              />
              Ends on
            </label>
            <input
              type="date"
              value={draft.recurrence.until}
              disabled={!recurrenceEditable || !recurring || draft.recurrence.until === ""}
              onChange={(event) => updateRecurrence({ until: event.target.value })}
            />
          </div>
        </div>

        <div className="section-title field-full">Participants</div>
        {participantGroup("Clients", "client", clients)}
        {participantGroup("Colleagues", "colleague", colleagues)}
        {participantGroup("Groups", "group", groups)}
      </div>
    </Modal>
  );
}

function ContactEditor({
  kind,
  initial,
  colleagues,
  busy,
  onCancel,
  onSave,
}: {
  kind: ContactKind;
  initial: ContactDocument;
  colleagues: ContactDoc[];
  busy: boolean;
  onCancel: () => void;
  onSave: (document: ContactDocument) => void;
}) {
  const [draft, setDraft] = useState<ContactDocument>(
    () => JSON.parse(JSON.stringify(initial)) as ContactDocument,
  );
  const update = (patch: Partial<ContactDocument>) =>
    setDraft((previous) => ({ ...previous, ...patch }));

  const toggleMember = (id: string) => {
    const members = draft.member_ids ?? [];
    update({
      member_ids: members.includes(id) ? members.filter((member) => member !== id) : [...members, id],
    });
  };

  return (
    <Modal
      title={`${initial.name ? "Edit" : "Add"} ${contactTitle(kind)}`}
      onClose={onCancel}
      footer={
        <>
          <button className="btn btn-ghost" type="button" onClick={onCancel}>
            Cancel
          </button>
          <button
            className="btn btn-primary"
            type="button"
            disabled={busy}
            onClick={() => onSave(draft)}
          >
            {busy ? "Saving…" : `Save ${contactTitle(kind)}`}
          </button>
        </>
      }
    >
      <div className="form-grid">
        <label className="field field-full">
          <span>Name</span>
          <input type="text" value={draft.name} onChange={(event) => update({ name: event.target.value })} />
        </label>
        {kind !== "groups" ? (
          <>
            <label className="field">
              <span>Email</span>
              <input
                type="email"
                value={draft.email ?? ""}
                onChange={(event) => update({ email: event.target.value })}
              />
            </label>
            <label className="field">
              <span>Phone</span>
              <input
                type="text"
                value={draft.phone ?? ""}
                onChange={(event) => update({ phone: event.target.value })}
              />
            </label>
          </>
        ) : null}
        {kind === "clients" ? (
          <>
            <label className="field">
              <span>City</span>
              <input
                type="text"
                value={draft.city ?? ""}
                onChange={(event) => update({ city: event.target.value })}
              />
            </label>
            <label className="field">
              <span>Country</span>
              <input
                type="text"
                value={draft.country ?? ""}
                onChange={(event) => update({ country: event.target.value })}
              />
            </label>
            <label className="field">
              <span>Time zone</span>
              <input
                type="text"
                value={draft.timezone ?? ""}
                onChange={(event) => update({ timezone: event.target.value })}
              />
            </label>
            <label className="field">
              <span>Birthday</span>
              <input
                type="date"
                value={draft.birthday ?? ""}
                onChange={(event) => update({ birthday: event.target.value })}
              />
            </label>
          </>
        ) : null}
        {kind !== "groups" ? (
          <label className="field field-full">
            <span>Notes</span>
            <textarea
              value={draft.notes ?? ""}
              onChange={(event) => update({ notes: event.target.value })}
            />
          </label>
        ) : (
          <div className="field field-full">
            <span>Members</span>
            {colleagues.length === 0 ? (
              <span className="hint">No colleagues yet. Add colleagues first.</span>
            ) : (
              <div className="checkbox-row">
                {colleagues.map((colleague) => (
                  <label key={colleague.id}>
                    <input
                      type="checkbox"
                      checked={(draft.member_ids ?? []).includes(colleague.id)}
                      onChange={() => toggleMember(colleague.id)}
                    />
                    {colleague.document.name || colleague.id}
                  </label>
                ))}
              </div>
            )}
          </div>
        )}
        {kind === "clients" ? (
          <div className="field field-full">
            <div className="checkbox-row">
              <label>
                <input
                  type="checkbox"
                  checked={draft.active ?? true}
                  onChange={(event) => update({ active: event.target.checked })}
                />
                Active
              </label>
            </div>
          </div>
        ) : null}
      </div>
    </Modal>
  );
}

type ScheduleEvent = {
  id: string;
  title: string;
  start: Temporal.PlainDate | Temporal.ZonedDateTime;
  end: Temporal.PlainDate | Temporal.ZonedDateTime;
  calendarId: string;
  occurrence: Occurrence;
};

function toScheduleEvents(state: CalendarState): ScheduleEvent[] {
  const timeZone = state.timezone || "UTC";
  const events: ScheduleEvent[] = [];
  for (const day of state.days) {
    for (const occurrence of day.occurrences) {
      const id = scheduleEventId(occurrence);
      if (occurrence.allDay) {
        events.push({
          id,
          title: occurrence.title || "Untitled event",
          start: Temporal.PlainDate.from(occurrence.start.slice(0, 10)),
          end: Temporal.PlainDate.from(occurrence.end.slice(0, 10)),
          calendarId: occurrence.kind === "personal" ? "personal" : "work",
          occurrence,
        });
      } else {
        events.push({
          id,
          title: occurrence.title || "Untitled event",
          start: Temporal.PlainDateTime.from(occurrence.start).toZonedDateTime(timeZone),
          end: Temporal.PlainDateTime.from(occurrence.end).toZonedDateTime(timeZone),
          calendarId: occurrence.kind === "personal" ? "personal" : "work",
          occurrence,
        });
      }
    }
  }
  return events;
}

function ScheduleMonth({
  state,
  onEventClick,
  onDateClick,
}: {
  state: CalendarState;
  onEventClick: (occurrence: Occurrence) => void;
  onDateClick: (date: string) => void;
}) {
  const eventsService = useState(() => createEventsServicePlugin())[0];
  const handlersRef = useRef({ onEventClick, onDateClick });
  handlersRef.current = { onEventClick, onDateClick };
  const monthView = useMemo(() => createViewMonthGrid(), []);
  const calendar = useCalendarApp({
    views: [monthView],
    defaultView: monthView.name,
    selectedDate: Temporal.PlainDate.from(state.selectedDate),
    events: toScheduleEvents(state),
    timezone: state.timezone || "UTC",
    isDark: true,
    firstDayOfWeek: 1,
    calendars: {
      work: {
        colorName: "work",
        darkColors: {
          main: "#8aa4ff",
          container: "#2c3554",
          onContainer: "#e6ebff",
        },
      },
      personal: {
        colorName: "personal",
        darkColors: {
          main: "#cf9cff",
          container: "#3a2f50",
          onContainer: "#f3e8ff",
        },
      },
    },
    callbacks: {
      onEventClick(calendarEvent) {
        const event = calendarEvent as unknown as ScheduleEvent;
        if (event.occurrence) {
          handlersRef.current.onEventClick(event.occurrence);
        }
      },
      onClickDate(date) {
        handlersRef.current.onDateClick(date.toString());
      },
    },
    plugins: [eventsService],
  });

  useEffect(() => {
    if (calendar) {
      eventsService.set(toScheduleEvents(state));
    }
  }, [calendar, eventsService, state]);

  if (!calendar) {
    return <div className="empty">Loading calendar…</div>;
  }
  return <ScheduleXCalendar calendarApp={calendar} />;
}

function CalendarPage() {
  const [bridge, setBridge] = useState<CalendarBridge | null>(null);
  const [state, setState] = useState<CalendarState | null>(null);
  const [banner, setBanner] = useState<Banner | null>(null);
  const [busy, setBusy] = useState<string | null>(null);
  const [selectedOccurrenceKey, setSelectedOccurrenceKey] = useState<string | null>(null);
  const [scopePrompt, setScopePrompt] = useState<ScopePrompt | null>(null);
  const [deleteTarget, setDeleteTarget] = useState<DeleteTarget | null>(null);
  const [editor, setEditor] = useState<EditorState | null>(null);
  const [contactsOpen, setContactsOpen] = useState(false);
  const [contactTab, setContactTab] = useState<ContactKind>("clients");
  const [contactEditor, setContactEditor] = useState<ContactEditorState | null>(null);
  const [contactDelete, setContactDelete] = useState<ContactDeleteTarget | null>(null);

  const applyState = useCallback((next: CalendarState) => {
    setState(next);
    if (next.error) {
      setBanner({ kind: "error", text: next.error });
    }
  }, []);

  const load = useCallback(async () => {
    if (!bridge) {
      return;
    }
    applyState(await invoke<CalendarState>((callback) => bridge.getState(callback)));
  }, [applyState, bridge]);

  useEffect(() => {
    let disposed = false;
    void getWebChannelObject<CalendarBridge>("cppwikiCalendar").then((object) => {
      if (disposed) {
        return;
      }
      if (!object) {
        setBanner({ kind: "error", text: "The Calendar web bridge is not available." });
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

  const selectedOccurrences =
    state?.days.find((day) => day.date === state.selectedDate)?.occurrences ?? [];
  const selectedOccurrence =
    selectedOccurrences.find((occurrence) => occurrenceKey(occurrence) === selectedOccurrenceKey) ??
    null;

  const changeMonth = async (year: number, month: number) => {
    if (!bridge) {
      return;
    }
    await run(
      "Updating calendar",
      () => invoke<CalendarState>((callback) => bridge.setMonth(year, month, callback)),
      (next) => applyState(next),
    );
  };

  const shiftMonth = async (delta: number) => {
    if (!state) {
      return;
    }
    const date = new Date(`${state.month}-01T00:00:00`);
    if (Number.isNaN(date.getTime())) {
      return;
    }
    date.setMonth(date.getMonth() + delta);
    await changeMonth(date.getFullYear(), date.getMonth() + 1);
  };

  const selectDate = async (date: string) => {
    if (!bridge) {
      return;
    }
    await run(
      "Selecting date",
      () => invoke<CalendarState>((callback) => bridge.selectDate(date, callback)),
      (next) => applyState(next),
    );
  };

  const changeFilter = async (filter: string) => {
    if (!bridge) {
      return;
    }
    await run(
      "Filtering events",
      () => invoke<CalendarState>((callback) => bridge.setKindFilter(filter, callback)),
      (next) => applyState(next),
    );
  };

  const goToToday = async () => {
    if (!bridge) {
      return;
    }
    await run(
      "Jumping to today",
      () => invoke<CalendarState>((callback) => bridge.goToToday(callback)),
      (next) => applyState(next),
    );
  };

  const createEvent = async () => {
    if (!bridge) {
      return;
    }
    await run(
      "Preparing event",
      () => invoke<CalendarResult>((callback) => bridge.newEvent(callback)),
      (result) => {
        if (!result.ok || !result.event) {
          setBanner({ kind: "error", text: result.error ?? "Could not prepare a new event." });
          return;
        }
        setEditor({
          event: result.event,
          allowRecurrence: true,
          scope: "series",
          occurrenceStart: "",
        });
      },
    );
  };

  const beginEdit = async (occurrence: Occurrence, scope: string) => {
    if (!bridge) {
      return;
    }
    await run(
      "Loading event",
      () =>
        invoke<CalendarResult>((callback) =>
          bridge.getEventForEdit(occurrence.documentId, occurrence.occurrenceStart, scope, callback),
        ),
      (result) => {
        if (!result.ok || !result.event) {
          setBanner({ kind: "error", text: result.error ?? "Could not load the event." });
          return;
        }
        setEditor({
          event: result.event,
          allowRecurrence: result.allowRecurrence ?? scope !== "this",
          editingId: occurrence.documentId,
          scope,
          occurrenceStart: occurrence.occurrenceStart,
        });
      },
    );
  };

  const requestEdit = (occurrence: Occurrence) => {
    if (occurrence.isRecurring) {
      setScopePrompt({ action: "edit", occurrence });
      return;
    }
    void beginEdit(occurrence, "series");
  };

  const requestDelete = (occurrence: Occurrence) => {
    if (occurrence.isRecurring) {
      setScopePrompt({ action: "delete", occurrence });
      return;
    }
    setDeleteTarget({ occurrence, scope: "series" });
  };

  const saveEditor = async (event: EventDocument) => {
    if (!bridge || !editor) {
      return;
    }
    const editingId = editor.editingId;
    const scope = editor.scope;
    const occurrenceStart = editor.occurrenceStart;
    await run(
      editingId ? "Saving event" : "Creating event",
      () =>
        editingId
          ? invoke<CalendarResult>((callback) =>
              bridge.updateEvent(
                editingId,
                JSON.stringify(event),
                scope,
                occurrenceStart,
                callback,
              ),
            )
          : invoke<CalendarResult>((callback) =>
              bridge.createEvent(JSON.stringify(event), callback),
            ),
      async (result) => {
        if (!result.ok) {
          setBanner({ kind: "error", text: result.error ?? "Could not save the event." });
          return;
        }
        setEditor(null);
        setBanner({ kind: "info", text: editingId ? "Event saved." : "Event created." });
        await load();
      },
    );
  };

  const confirmDelete = async () => {
    if (!bridge || !deleteTarget) {
      return;
    }
    const target = deleteTarget;
    await run(
      "Deleting event",
      () =>
        invoke<CalendarResult>((callback) =>
          bridge.deleteEvent(
            target.occurrence.documentId,
            target.scope,
            target.occurrence.occurrenceStart,
            callback,
          ),
        ),
      async (result) => {
        setDeleteTarget(null);
        if (!result.ok) {
          setBanner({ kind: "error", text: result.error ?? "Could not delete the event." });
          return;
        }
        setBanner({ kind: "info", text: "Event moved to trash." });
        await load();
      },
    );
  };

  const saveContact = async (kind: ContactKind, id: string | undefined, document: ContactDocument) => {
    if (!bridge) {
      return;
    }
    const payload = JSON.stringify(document);
    let action: () => Promise<CalendarResult>;
    if (kind === "clients") {
      action = id
        ? () => invoke<CalendarResult>((callback) => bridge.updateClient(id, payload, callback))
        : () => invoke<CalendarResult>((callback) => bridge.createClient(payload, callback));
    } else if (kind === "colleagues") {
      action = id
        ? () => invoke<CalendarResult>((callback) => bridge.updateColleague(id, payload, callback))
        : () => invoke<CalendarResult>((callback) => bridge.createColleague(payload, callback));
    } else {
      action = id
        ? () => invoke<CalendarResult>((callback) => bridge.updateGroup(id, payload, callback))
        : () => invoke<CalendarResult>((callback) => bridge.createGroup(payload, callback));
    }
    await run(
      id ? "Saving contact" : "Creating contact",
      action,
      async (result) => {
        if (!result.ok) {
          setBanner({ kind: "error", text: result.error ?? "Could not save the contact." });
          return;
        }
        setContactEditor(null);
        setBanner({ kind: "info", text: "Contact saved." });
        await load();
      },
    );
  };

  const confirmContactDelete = async () => {
    if (!bridge || !contactDelete) {
      return;
    }
    const target = contactDelete;
    let action: () => Promise<CalendarResult>;
    if (target.kind === "clients") {
      action = () => invoke<CalendarResult>((callback) => bridge.deleteClient(target.id, callback));
    } else if (target.kind === "colleagues") {
      action = () =>
        invoke<CalendarResult>((callback) => bridge.deleteColleague(target.id, callback));
    } else {
      action = () => invoke<CalendarResult>((callback) => bridge.deleteGroup(target.id, callback));
    }
    await run(
      "Deleting contact",
      action,
      async (result) => {
        setContactDelete(null);
        if (!result.ok) {
          setBanner({ kind: "error", text: result.error ?? "Could not delete the contact." });
          return;
        }
        setBanner({ kind: "info", text: "Contact moved to trash." });
        await load();
      },
    );
  };

  const openContacts = () => {
    setContactsOpen(true);
    void load().catch((error) => setBanner({ kind: "error", text: errorText(error) }));
  };

  const closeContacts = () => {
    setContactsOpen(false);
    setContactEditor(null);
    setContactDelete(null);
  };

  const contactList =
    state == null
      ? []
      : contactTab === "clients"
        ? state.clients
        : contactTab === "colleagues"
          ? state.colleagues
          : state.groups;

  if (!bridge) {
    return (
      <div className="plugin-root calendar-page">
        <div className="plugin-banner plugin-banner-info">Connecting to the Calendar bridge…</div>
        {banner ? <div className={`plugin-banner plugin-banner-${banner.kind}`}>{banner.text}</div> : null}
      </div>
    );
  }

  return (
    <div className="plugin-root calendar-page">
      <header className="plugin-header">
        <div>
          <h1>Calendar</h1>
          <p>Month view with recurring work and personal events, clients, colleagues and groups.</p>
        </div>
        <div className="plugin-header-actions">
          <button className="btn" type="button" disabled={busy !== null} onClick={() => void createEvent()}>
            New event
          </button>
          <button className="btn btn-ghost" type="button" onClick={openContacts}>
            Contacts…
          </button>
        </div>
      </header>

      {banner ? <div className={`plugin-banner plugin-banner-${banner.kind}`}>{banner.text}</div> : null}

      <div className="calendar-toolbar">
        <button
          className="btn"
          type="button"
          disabled={busy !== null || !state}
          aria-label="Previous month"
          onClick={() => void shiftMonth(-1)}
        >
          ‹
        </button>
        <span className="month-label">{state?.monthLabel ?? "Loading…"}</span>
        <button
          className="btn"
          type="button"
          disabled={busy !== null || !state}
          aria-label="Next month"
          onClick={() => void shiftMonth(1)}
        >
          ›
        </button>
        <button className="btn" type="button" disabled={busy !== null} onClick={() => void goToToday()}>
          Today
        </button>
        <select
          aria-label="Event filter"
          value={state?.kindFilter ?? "all"}
          disabled={busy !== null}
          onChange={(event) => void changeFilter(event.target.value)}
        >
          <option value="all">All events</option>
          <option value="work">Work</option>
          <option value="personal">Personal</option>
        </select>
        <span className="hint">{state?.summary ?? ""}</span>
      </div>

      <div className="calendar-layout">
        <div className="calendar-grid-wrap">
          <div className="calendar-schedule">
            {state ? (
              <ScheduleMonth
                key={`${state.month}|${state.selectedDate}`}
                state={state}
                onEventClick={requestEdit}
                onDateClick={(date) => {
                  void selectDate(date);
                }}
              />
            ) : (
              <div className="empty">Loading calendar…</div>
            )}
          </div>
        </div>

        <aside className="panel calendar-side">
          <div className="panel-head">
            <h2>{state ? longDate(state.selectedDate) : "Selected day"}</h2>
            <span className="panel-count">{selectedOccurrences.length}</span>
          </div>
          <div className="occurrence-list" role="listbox" aria-label="Events on the selected day">
            {selectedOccurrences.length === 0 ? (
              <div className="empty">No events on this day.</div>
            ) : (
              selectedOccurrences.map((occurrence) => (
                <button
                  key={occurrenceKey(occurrence)}
                  type="button"
                  className={`occurrence-item${
                    selectedOccurrenceKey === occurrenceKey(occurrence) ? " selected" : ""
                  }`}
                  role="option"
                  aria-selected={selectedOccurrenceKey === occurrenceKey(occurrence)}
                  onClick={() => setSelectedOccurrenceKey(occurrenceKey(occurrence))}
                  onDoubleClick={() => requestEdit(occurrence)}
                >
                  <span className="list-item-title">
                    {occurrence.title || "Untitled event"}
                  </span>
                  <span className="list-item-meta">
                    {timeLabel(occurrence)} · {kindLabel(occurrence.kind)}
                    {occurrence.isRecurring ? " · repeats" : ""}
                  </span>
                  {occurrence.participants ? (
                    <span className="list-item-meta">{occurrence.participants}</span>
                  ) : null}
                </button>
              ))
            )}
          </div>
          <div className="panel-foot">
            <button
              className="btn"
              type="button"
              disabled={!selectedOccurrence || busy !== null}
              onClick={() => selectedOccurrence && requestEdit(selectedOccurrence)}
            >
              Edit
            </button>
            <button
              className="btn btn-danger"
              type="button"
              disabled={!selectedOccurrence || busy !== null}
              onClick={() => selectedOccurrence && requestDelete(selectedOccurrence)}
            >
              Delete
            </button>
          </div>
        </aside>
      </div>

      {scopePrompt ? (
        <Modal
          title={scopePrompt.action === "edit" ? "Edit repeating event" : "Delete repeating event"}
          subtitle="This event is part of a repeating series. What should change?"
          onClose={() => setScopePrompt(null)}
          footer={
            <>
              <button className="btn" type="button" onClick={() => setScopePrompt(null)}>
                Cancel
              </button>
              <button
                className="btn"
                type="button"
                onClick={() => {
                  const target = scopePrompt;
                  setScopePrompt(null);
                  if (target.action === "edit") {
                    void beginEdit(target.occurrence, "this");
                  } else {
                    setDeleteTarget({ occurrence: target.occurrence, scope: "this" });
                  }
                }}
              >
                This event
              </button>
              <button
                className="btn"
                type="button"
                onClick={() => {
                  const target = scopePrompt;
                  setScopePrompt(null);
                  if (target.action === "edit") {
                    void beginEdit(target.occurrence, "future");
                  } else {
                    setDeleteTarget({ occurrence: target.occurrence, scope: "future" });
                  }
                }}
              >
                This and future
              </button>
              <button
                className="btn btn-primary"
                type="button"
                onClick={() => {
                  const target = scopePrompt;
                  setScopePrompt(null);
                  if (target.action === "edit") {
                    void beginEdit(target.occurrence, "series");
                  } else {
                    setDeleteTarget({ occurrence: target.occurrence, scope: "series" });
                  }
                }}
              >
                Whole series
              </button>
            </>
          }
        >
          <p className="modal-body-text">
            Whole series affects every occurrence. “This and future” keeps earlier occurrences in the
            existing series.
          </p>
        </Modal>
      ) : null}

      {deleteTarget ? (
        <Modal
          title="Delete event"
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
                Delete
              </button>
            </>
          }
        >
          <p className="modal-body-text">
            Move “{deleteTarget.occurrence.title || "this event"}” to trash?
          </p>
        </Modal>
      ) : null}

      {editor ? (
        <EventEditor
          key={`${editor.editingId ?? "new"}|${editor.scope}|${editor.occurrenceStart}`}
          event={editor.event}
          allowRecurrence={editor.allowRecurrence}
          clients={state?.clients ?? []}
          colleagues={state?.colleagues ?? []}
          groups={state?.groups ?? []}
          busy={busy !== null}
          onCancel={() => setEditor(null)}
          onSave={(event) => void saveEditor(event)}
        />
      ) : null}

      {contactsOpen ? (
        <Modal
          title="Contacts"
          subtitle="Clients, colleagues and groups used by work events."
          wide
          onClose={closeContacts}
          footer={
            <button className="btn btn-ghost" type="button" onClick={closeContacts}>
              Close
            </button>
          }
        >
          <div className="contact-tabs" role="tablist" aria-label="Contact kind">
            {(
              [
                ["clients", "Clients", state?.clients.length ?? 0],
                ["colleagues", "Colleagues", state?.colleagues.length ?? 0],
                ["groups", "Groups", state?.groups.length ?? 0],
              ] as [ContactKind, string, number][]
            ).map(([kind, label, count]) => (
              <button
                key={kind}
                type="button"
                role="tab"
                aria-selected={contactTab === kind}
                className={`contact-tab${contactTab === kind ? " active" : ""}`}
                onClick={() => setContactTab(kind)}
              >
                {label} ({count})
              </button>
            ))}
          </div>
          <div className="contact-toolbar">
            <span className="hint">Contacts are normal CppWiki documents and can be reused by events.</span>
            <button
              className="btn btn-primary"
              type="button"
              disabled={busy !== null}
              onClick={() =>
                setContactEditor({ kind: contactTab, document: emptyContact(contactTab) })
              }
            >
              Add {contactTitle(contactTab)}
            </button>
          </div>
          {contactList.length === 0 ? (
            <div className="empty">No {contactTab} yet.</div>
          ) : (
            <div className="contact-list">
              {contactList.map((contact) => (
                <div key={contact.id} className="contact-row">
                  <div className="contact-row-main">
                    <div className="contact-name">{contact.document.name || contact.id}</div>
                    <div className="contact-meta">
                      {contactMeta(contactTab, contact.document)}
                    </div>
                  </div>
                  <div className="contact-actions">
                    <button
                      className="btn btn-small"
                      type="button"
                      disabled={busy !== null}
                      onClick={() =>
                        setContactEditor({
                          kind: contactTab,
                          id: contact.id,
                          document: JSON.parse(JSON.stringify(contact.document)) as ContactDocument,
                        })
                      }
                    >
                      Edit
                    </button>
                    <button
                      className="btn btn-small btn-danger"
                      type="button"
                      disabled={busy !== null}
                      onClick={() =>
                        setContactDelete({
                          kind: contactTab,
                          id: contact.id,
                          name: contact.document.name || contact.id,
                        })
                      }
                    >
                      Delete
                    </button>
                  </div>
                </div>
              ))}
            </div>
          )}
        </Modal>
      ) : null}

      {contactEditor ? (
        <ContactEditor
          key={`${contactEditor.kind}-${contactEditor.id ?? "new"}`}
          kind={contactEditor.kind}
          initial={contactEditor.document}
          colleagues={state?.colleagues ?? []}
          busy={busy !== null}
          onCancel={() => setContactEditor(null)}
          onSave={(document) => void saveContact(contactEditor.kind, contactEditor.id, document)}
        />
      ) : null}

      {contactDelete ? (
        <Modal
          title={`Delete ${contactTitle(contactDelete.kind)}`}
          onClose={() => setContactDelete(null)}
          footer={
            <>
              <button className="btn btn-ghost" type="button" onClick={() => setContactDelete(null)}>
                Cancel
              </button>
              <button
                className="btn btn-danger"
                type="button"
                disabled={busy !== null}
                onClick={() => void confirmContactDelete()}
              >
                Delete
              </button>
            </>
          }
        >
          <p className="modal-body-text">
            Move “{contactDelete.name}” to trash? Existing events keep their participant reference.
          </p>
        </Modal>
      ) : null}
    </div>
  );
}

const root = document.getElementById("root");
if (root) {
  createRoot(root).render(<CalendarPage />);
}
