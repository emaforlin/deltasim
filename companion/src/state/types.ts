// The messages the window gets: the exporter's events (docs/architecture/exporter-ipc.md)
// and the client's own, `link` and `start_error` (docs/architecture/companion.md).

export interface Bindings {
  /** Key names as the exporter writes them; "" is none. */
  key_next: string;
  key_prev: string;
  /** Wheel or joystick buttons from 1; 0 is none. */
  button_next: number;
  button_prev: number;
  /** -1: the first one. */
  joystick: number;
}

export interface Joystick {
  id: number;
  name: string;
}

export interface Settings {
  port: string;
  game: string;
  record_path: string;
  record_enabled: boolean;
  autostart_streaming: boolean;
  bindings: Bindings;
  recent_skins: string[];
}

export type SettingsPatch = Partial<
  Pick<Settings, "port" | "game" | "record_enabled" | "autostart_streaming">
> & { bindings?: Partial<Bindings> };

/** The Rust side's `DashCommand` (exporter-client/src/dash_command.rs). */
export type DashCommand =
  | { do: "next_page" | "previous_page" | "reload_skin" | "reboot" }
  | { do: "page"; index: number }
  | { do: "skin"; name: string }
  | { do: "backlight"; on: boolean }
  | { do: "overlay"; mode: "show" | "hide" | "toggle" };

export type CaptureTarget = "key" | "button";

export interface Port {
  port: string;
  description: string;
}

export interface SessionState {
  running: boolean;
  serial: "off" | "open" | "lost";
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
  | { event: "firmware"; phase: string }
  | {
      event: "captured";
      target: CaptureTarget;
      key?: string;
      button?: number;
      joystick?: number;
      cancelled?: boolean;
    }
  // What the views of later tickets use.
  | { event: "progress" | "result" }
);

export interface Snapshot {
  seq: number;
  events: ExporterEvent[];
}
