// Values and states as the views show them.

import type { AppState } from "./reducer.ts";

export const NO_VALUE = "--";

const numberOr = (value: number | null | undefined, text: (value: number) => string) =>
  value === null || value === undefined ? NO_VALUE : text(value);

export const formatGear = (gear: number | null | undefined) =>
  numberOr(gear, (g) => (g < 0 ? "R" : g === 0 ? "N" : String(g)));

export const formatWhole = (value: number | null | undefined) =>
  numberOr(value, (v) => String(Math.round(v)));

export const formatFuel = (fuel: number | null | undefined) =>
  numberOr(fuel, (f) => `${f.toFixed(1)} L`);

/** m:ss.mmm */
export const formatLap = (ms: number | null | undefined) =>
  numberOr(ms, (value) => {
    const seconds = Math.floor(value / 1000);
    const pad = (n: number, width: number) => String(n).padStart(width, "0");
    return `${Math.floor(seconds / 60)}:${pad(seconds % 60, 2)}.${pad(value % 1000, 3)}`;
  });

export type Tone = "ok" | "warn" | "danger" | "muted";

export interface Status {
  tone: Tone;
  /** In the status bar, where it stands alone. */
  bar: string;
  /** In the card, next to its name. */
  card: string;
}

const GAMES: Record<string, string> = {
  auto: "Auto-detect",
  acc: "Assetto Corsa Competizione",
  iracing: "iRacing",
};

export const gameOptions = Object.entries(GAMES).map(([value, label]) => ({ value, label }));

/** null while the exporter runs. */
export function linkStatus(state: AppState): Status | null {
  switch (state.link) {
    case "running":
      return null;
    case "starting":
      return { tone: "muted", bar: "Starting the exporter…", card: "Starting…" };
    case "restarting":
      return { tone: "danger", bar: "Exporter stopped, restarting…", card: "Restarting…" };
    case "failed":
    case "ended":
      return { tone: "danger", bar: "Exporter stopped", card: "Stopped" };
  }
}

export function dashStatus({ session, settings }: AppState): Status {
  if (!session?.running) {
    return settings && !settings.port
      ? { tone: "muted", bar: "No dash port chosen", card: "No port chosen" }
      : { tone: "muted", bar: "Dash not connected", card: "Not connected" };
  }
  if (session.serial === "off") {
    return { tone: "warn", bar: "No dash port chosen", card: "No port chosen" };
  }
  if (session.serial === "searching") {
    return { tone: "warn", bar: "Looking for the dash…", card: "Looking for it…" };
  }
  if (session.serial === "lost") {
    return { tone: "danger", bar: "Dash connection lost", card: "Connection lost" };
  }
  if (!session.dash) {
    // The port is open, but what is on it has not said it is a dash.
    return { tone: "warn", bar: `Waiting for the dash on ${session.port}`, card: "Waiting for an answer" };
  }
  return {
    tone: "ok",
    bar: `Dash connected · fw ${session.dash.fw ?? "unknown"}`,
    card: "Connected",
  };
}

export function gameStatus({ session, telemetry }: AppState): Status {
  if (!session?.running) return { tone: "muted", bar: "Not streaming", card: NO_VALUE };
  const game = session.game ?? "a game";
  if (!session.live) return { tone: "warn", bar: `Waiting for ${game}`, card: `Waiting for ${game}` };
  const rate = telemetry?.fps == null ? "" : ` ${formatWhole(telemetry.fps)} fps`;
  return { tone: "ok", bar: `${game}${rate}`, card: game };
}
