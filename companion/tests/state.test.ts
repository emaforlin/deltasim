import { describe, expect, it } from "vitest";
import {
  dashStatus,
  formatFuel,
  formatGear,
  formatLap,
  formatWhole,
  gameStatus,
  linkStatus,
} from "../src/state/format.ts";
import { initialState, LOG_LINES, reducer, type AppState } from "../src/state/reducer.ts";
import type { ExporterEvent } from "../src/state/types.ts";
import { link, log, play, settings, state, telemetry, firmware } from "./events.ts";

describe("reducer", () => {
  it("folds the events in", () => {
    const now = play(link("running"), settings({ port: "COM5" }), state({ live: true }), telemetry());
    expect(now.link).toBe("running");
    expect(now.settings?.port).toBe("COM5");
    expect(now.telemetry?.rpm).toBe(7450);
    expect(now.seq).toBe(4);
  });

  it("forgets the session when the exporter stops, and keeps the settings", () => {
    const now = play(link("running"), settings(), state({ live: true }), telemetry(), link("restarting", "It died."));
    expect(now.session).toBeNull();
    expect(now.telemetry).toBeNull();
    expect(now.linkMessage).toBe("It died.");
    expect(now.settings).not.toBeNull();
  });

  it("shows no old values once the game stops sending", () => {
    expect(play(state({ live: true }), telemetry(), state({ live: false })).telemetry).toBeNull();
  });

  it("keeps the last lines of the log", () => {
    const now = play(...Array.from({ length: LOG_LINES + 5 }, (_, i) => log(`line ${i}`)));
    expect(now.log).toHaveLength(LOG_LINES);
    expect(now.log[0]!.text).toBe("line 5");
  });

  it("ignores an event the snapshot already had", () => {
    const events = [{ ...log("a"), seq: 1 }, { ...log("b"), seq: 2 }] as ExporterEvent[];
    let now = reducer(initialState, { type: "snapshot", snapshot: { seq: 2, events } });
    now = reducer(now, { type: "event", event: events[1]! });
    now = reducer(now, { type: "event", event: { ...log("c"), seq: 3 } as ExporterEvent });
    expect(now.log.map((line) => line.text)).toEqual(["a", "b", "c"]);
  });

  it("adds what came before to events that overtook the snapshot", () => {
    // Event 3 arrives first; the snapshot was taken after event 2.
    let now = reducer(initialState, { type: "event", event: { ...log("c"), seq: 3 } as ExporterEvent });
    const events = [{ ...settings({ port: "COM5" }), seq: 1 }, { ...log("b"), seq: 2 }] as ExporterEvent[];
    now = reducer(now, { type: "snapshot", snapshot: { seq: 2, events } });
    expect(now.settings?.port).toBe("COM5");
    expect(now.log.map((line) => line.text)).toEqual(["b", "c"]);
    expect(now.seq).toBe(3);
  });
});

describe("the firmware's phase", () => {
  it("is folded in, and forgotten with the process that said it", () => {
    expect(play(link("running")).firmwarePhase).toBeNull();
    expect(play(link("running"), firmware("sending"), firmware("testing")).firmwarePhase).toBe("testing");
    expect(play(link("running"), firmware("sending"), link("restarting")).firmwarePhase).toBeNull();
  });
});

describe("values", () => {
  it("formats them", () => {
    expect([-1, 0, 5, null].map(formatGear)).toEqual(["R", "N", "5", "--"]);
    expect([212.4, 0, null].map(formatWhole)).toEqual(["212", "0", "--"]);
    expect([38.2, 40, null].map(formatFuel)).toEqual(["38.2 L", "40.0 L", "--"]);
    expect([108311, 59007, 600000, null].map(formatLap)).toEqual(["1:48.311", "0:59.007", "10:00.000", "--"]);
  });
});

describe("status", () => {
  const bar = (of: (state: AppState) => { bar: string } | null, ...events: Parameters<typeof play>) =>
    of(play(link("running"), settings({ port: "COM5" }), ...events))?.bar;

  it("tells the dash's state", () => {
    expect(bar(dashStatus)).toBe("Dash not connected");
    expect(bar(dashStatus, settings({ port: "" }))).toBe("No dash port chosen");
    expect(bar(dashStatus, state({ serial: "off", dash: null }))).toBe("No dash port chosen");
    expect(bar(dashStatus, state({ dash: null }))).toBe("Waiting for the dash on COM5");
    expect(bar(dashStatus, state())).toBe("Dash connected · fw 0.1.0");
    expect(bar(dashStatus, state({ dash: { fw: null, protocol: null } }))).toBe("Dash connected · fw unknown");
    expect(bar(dashStatus, state({ serial: "lost", dash: null }))).toBe("Dash connection lost");
  });

  it("tells the game's state", () => {
    expect(bar(gameStatus)).toBe("Not streaming");
    expect(bar(gameStatus, state({ live: false }))).toBe("Waiting for iRacing");
    expect(bar(gameStatus, state({ live: false, game: null }))).toBe("Waiting for a game");
    expect(bar(gameStatus, state({ live: true }), telemetry())).toBe("iRacing 60 fps");
  });

  it("tells the exporter's state", () => {
    expect(bar(linkStatus)).toBeUndefined();
    expect(bar(linkStatus, link("restarting"))).toBe("Exporter stopped, restarting…");
    expect(bar(linkStatus, link("failed"))).toBe("Exporter stopped");
  });
});
