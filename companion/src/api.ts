// The Rust side (src-tauri/src/main.rs).

import { invoke } from "@tauri-apps/api/core";
import { listen } from "@tauri-apps/api/event";
import type {
  CaptureTarget,
  DashCommand,
  ExporterEvent,
  Joystick,
  Port,
  SettingsPatch,
  Snapshot,
} from "./state/types.ts";

export interface Api {
  startStreaming(): Promise<void>;
  stopStreaming(): Promise<void>;
  setSettings(patch: SettingsPatch): Promise<void>;
  listPorts(): Promise<Port[]>;
  chooseRecordFile(current: string): Promise<void>;
  openLogFolder(): Promise<void>;
  listJoysticks(): Promise<Joystick[]>;
  send(command: DashCommand): Promise<void>;
  capture(target: CaptureTarget): Promise<void>;
  cancelCapture(): Promise<void>;
}

export const api: Api = {
  startStreaming: () => invoke("start_streaming"),
  stopStreaming: () => invoke("stop_streaming"),
  setSettings: (patch) => invoke("set_settings", { patch }),
  listPorts: () => invoke("list_ports"),
  chooseRecordFile: (current) => invoke("choose_record_file", { current }),
  openLogFolder: () => invoke("open_log_folder"),
  listJoysticks: () => invoke("list_joysticks"),
  send: (command) => invoke("send_command", { command }),
  capture: (target) => invoke("capture", { target }),
  cancelCapture: () => invoke("cancel_capture"),
};

/** Listens first and asks for the snapshot second, so that no event falls in between. */
export function subscribe(
  onEvent: (event: ExporterEvent) => void,
  onSnapshot: (snapshot: Snapshot) => void,
  onError: (error: unknown) => void,
): () => void {
  let active = true;
  const unlisten = listen<ExporterEvent>("exporter", ({ payload }) => {
    if (active) onEvent(payload);
  });
  unlisten
    .then(() => invoke<Snapshot>("get_snapshot"))
    .then((snapshot) => {
      if (active) onSnapshot(snapshot);
    })
    .catch(onError);
  return () => {
    active = false;
    void unlisten.then((stop) => stop()).catch(() => {});
  };
}

/** What a failed command rejects with is `{code, message}`. */
export function errorMessage(error: unknown): string {
  if (typeof error === "object" && error !== null && "message" in error) return String(error.message);
  return String(error);
}
