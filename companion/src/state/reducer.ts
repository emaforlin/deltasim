// The window's state, folded from the numbered events.

import type {
  ExporterEvent,
  LinkStatus,
  SessionState,
  Settings,
  Snapshot,
  Telemetry,
} from "./types.ts";

export const LOG_LINES = 500;

export interface LogLine {
  seq: number;
  time: number;
  level: "info" | "error";
  text: string;
}

export interface AppState {
  /** The last event folded in; one with this number or a lower one is a repeat. */
  seq: number;
  /** Events that arrived before the first snapshot, which goes under them; null after it. */
  early: ExporterEvent[] | null;
  link: LinkStatus;
  linkMessage: string | null;
  session: SessionState | null;
  telemetry: Telemetry | null;
  settings: Settings | null;
  /** The `phase` of the last `firmware` event; null without an exporter. */
  firmwarePhase: string | null;
  /** Why the last session could not start. */
  startError: string | null;
  log: LogLine[];
}

export const initialState: AppState = {
  seq: 0,
  early: [],
  link: "starting",
  linkMessage: null,
  session: null,
  telemetry: null,
  settings: null,
  firmwarePhase: null,
  startError: null,
  log: [],
};

export type Action =
  | { type: "event"; event: ExporterEvent }
  | { type: "snapshot"; snapshot: Snapshot }
  | { type: "start_error"; message: string | null };

export function reducer(state: AppState, action: Action): AppState {
  switch (action.type) {
    case "event":
      if (state.early) return { ...state, early: [...state.early, action.event] };
      return foldNew(state, action.event);
    case "snapshot": {
      const { seq, events } = action.snapshot;
      if (seq < state.seq) return state;
      const folded = { ...events.reduce(fold, initialState), seq, early: null };
      return (state.early ?? []).reduce(foldNew, folded);
    }
    case "start_error":
      return { ...state, startError: action.message };
  }
}

const foldNew = (state: AppState, event: ExporterEvent): AppState =>
  event.seq > state.seq ? fold(state, event) : state;

function fold(state: AppState, event: ExporterEvent): AppState {
  const next = { ...state, seq: event.seq };
  switch (event.event) {
    case "link":
      next.link = event.status;
      next.linkMessage = event.message;
      if (event.status !== "running") {
        next.session = null;
        next.telemetry = null;
        next.firmwarePhase = null;
      }
      return next;
    case "firmware":
      next.firmwarePhase = event.phase;
      return next;
    case "state":
      next.session = event;
      if (!event.live) next.telemetry = null;
      return next;
    case "telemetry":
      next.telemetry = event;
      return next;
    case "settings":
      next.settings = event.settings;
      return next;
    case "start_error":
      next.startError = event.message;
      return next;
    case "log": {
      const { seq, time, level, text } = event;
      next.log = [...state.log, { seq, time, level, text }].slice(-LOG_LINES);
      return next;
    }
    default:
      return next;
  }
}
