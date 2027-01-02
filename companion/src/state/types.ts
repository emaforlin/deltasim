// The messages the window gets: the exporter's events (docs/architecture/exporter-ipc.md)
// and the client's own, `link` and `start_error` (docs/architecture/companion.md).

export interface Settings {
  port: string;
  game: string;
  record_path: string;
  record_enabled: boolean;
  autostart_streaming: boolean;
}

export type SettingsPatch = Partial<Omit<Settings, "record_path">>;

export interface Port {
  port: string;
  description: string;
}

export interface SessionState {
  running: boolean;
  serial: "off" | "searching" | "open" | "lost";
  port: string | null;
  game: string | null;
  live: boolean;
  recording: boolean;
  /** null: no answer yet. fw null: a dash that never answered (pre-1.0). */
  dash: { fw: string | null; protocol: string | null } | null;
}

export interface Telemetry {
  fps: number | null;
  gear: number | null;
  rpm: number | null;
  speed: number | null;
  fuel: number | null;
  lap_time_ms: number | null;
}

export type LinkStatus = "starting" | "running" | "restarting" | "failed" | "ended";

export type ExporterEvent = { seq: number } & (
  | { event: "link"; status: LinkStatus; message: string | null }
  | { event: "start_error"; message: string | null }
  | ({ event: "state" } & SessionState)
  | ({ event: "telemetry" } & Telemetry)
  | { event: "settings"; settings: Settings }
  | { event: "log"; level: "info" | "error"; text: string; time: number }
  // What the views of later tickets use.
  | { event: "firmware" | "progress" | "result" | "captured" }
);

export interface Snapshot {
  seq: number;
  events: ExporterEvent[];
}
