// Events as the exporter sends them, and a state after some of them.

import { initialState, reducer, type AppState } from "../src/state/reducer.ts";
import type { ExporterEvent, LinkStatus, SessionState, Settings } from "../src/state/types.ts";

type Unnumbered = ExporterEvent extends infer E ? (E extends unknown ? Omit<E, "seq"> : never) : never;

export const link = (status: LinkStatus, message: string | null = null): Unnumbered => ({
  event: "link",
  status,
  message,
});

export const settings = (changes: Partial<Settings> = {}): Unnumbered => ({
  event: "settings",
  settings: {
    port: "",
    game: "auto",
    record_path: "",
    record_enabled: false,
    autostart_streaming: false,
    bindings: { key_next: "", key_prev: "", button_next: 0, button_prev: 0, joystick: -1 },
    recent_skins: [],
    ...changes,
  },
});

export const state = (changes: Partial<SessionState> = {}): Unnumbered => ({
  event: "state",
  running: true,
  serial: "open",
  port: "COM5",
  game: "iRacing",
  live: false,
  recording: false,
  dash: { fw: "0.1.0", protocol: "1.1" },
  ...changes,
});

export const telemetry = (): Unnumbered => ({
  event: "telemetry",
  fps: 60,
  gear: 5,
  rpm: 7450,
  speed: 212.3,
  fuel: 38.2,
  lap_time_ms: 108311,
});

export const firmware = (phase: string): Unnumbered => ({ event: "firmware", phase });

export const log = (text: string): Unnumbered => ({ event: "log", level: "info", text, time: 0 });

export const play = (...events: Unnumbered[]): AppState =>
  events.reduce<AppState>(
    (now, event, i) => reducer(now, { type: "event", event: { ...event, seq: i + 1 } as ExporterEvent }),
    reducer(initialState, { type: "snapshot", snapshot: { seq: 0, events: [] } }),
  );
