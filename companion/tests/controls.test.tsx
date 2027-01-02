// The Controls view: what it allows, what it sends and what it draws.

import { describe, expect, it, vi } from "vitest";
import {
  BindingCapture,
  checkSkin,
  clearedBinding,
  commandsBlocked,
  pageIndex,
  type Slot,
} from "../src/state/controls.ts";
import type { ExporterEvent } from "../src/state/types.ts";
import { firmware, link, play, state } from "./events.ts";

const streaming = [link("running"), state()];

describe("commands", () => {
  it("are blocked for the first reason that applies", () => {
    expect(commandsBlocked(play(link("restarting"), firmware("sending")))).toBe("The exporter is not running.");
    expect(commandsBlocked(play(link("running")))).toBe("Start streaming to send commands.");
    expect(commandsBlocked(play(link("running"), state({ running: false }), firmware("sending")))).toBe(
      "Start streaming to send commands.",
    );
    for (const phase of ["sending", "testing"]) {
      expect(commandsBlocked(play(...streaming, firmware(phase)))).toBe("The dash is updating its firmware.");
    }
    for (const phase of ["downloading", "downloaded", "checked", "unchecked"]) {
      expect(commandsBlocked(play(...streaming, firmware(phase)))).toBeNull();
    }
  });
});

describe("what is typed", () => {
  it("trims a skin name and counts its UTF-8 bytes", () => {
    expect(checkSkin(" \tgt3 \t")).toEqual({ name: "gt3", ok: true, error: null });
    expect(checkSkin("  ")).toEqual({ name: "", ok: false, error: null });
    expect(checkSkin("a".repeat(32))).toMatchObject({ ok: true, error: null });
    expect(checkSkin(` ${"a".repeat(32)} `)).toMatchObject({ ok: true });
    expect(checkSkin("a".repeat(33))).toMatchObject({ ok: false, error: "At most 32 bytes." });
    expect(checkSkin("ñ".repeat(16))).toMatchObject({ ok: true });
    expect(checkSkin("ñ".repeat(17))).toMatchObject({ ok: false, error: "At most 32 bytes." });
  });

  it("takes a page from 0 to 255", () => {
    expect(["0", "7", "255"].map(pageIndex)).toEqual([0, 7, 255]);
    expect(["", "256", "-1", "1.5", "0001", "1e2", " 1"].map(pageIndex)).toEqual(Array(7).fill(null));
  });

  it("clears a key with nothing and a button with 0", () => {
    expect(clearedBinding("key_next")).toEqual({ key_next: "" });
    expect(clearedBinding("button_prev")).toEqual({ button_prev: 0 });
  });
});

const captured = (changes: object = {}) =>
  ({ seq: 1, event: "captured", target: "key", ...changes }) as ExporterEvent;

function bench(request: () => Promise<void> = () => Promise.resolve()) {
  const api = { capture: vi.fn(request), cancelCapture: vi.fn(() => Promise.resolve()) };
  const on = { slot: vi.fn(), binding: vi.fn(), error: vi.fn() };
  return { api, on, capture: new BindingCapture(api, on) };
}

describe("a capture", () => {
  it.each<[Slot, string, object, object]>([
    ["key_next", "key", { key: "F9" }, { key_next: "F9" }],
    ["key_prev", "key", { key: "Enter" }, { key_prev: "Enter" }],
    ["button_next", "button", { button: 5, joystick: 1 }, { button_next: 5, joystick: 1 }],
    ["button_prev", "button", { button: 6, joystick: 0 }, { button_prev: 6, joystick: 0 }],
  ])("for %s asks for a %s and binds what was pressed", (slot, target, press, patch) => {
    const { api, on, capture } = bench();
    capture.start(slot);
    expect(api.capture).toHaveBeenCalledWith(target);
    expect(capture.slot).toBe(slot);
    capture.onEvent(captured(press));
    expect(on.binding.mock.calls).toEqual([[patch]]);
    expect(on.slot.mock.calls).toEqual([[slot], [null]]);
  });

  it("is the only one until the exporter says how it ended", () => {
    const { api, capture } = bench();
    capture.start("key_next");
    capture.start("button_prev");
    capture.cancel();
    capture.start("button_prev");
    expect(api.capture).toHaveBeenCalledTimes(1);
    expect(api.cancelCapture).toHaveBeenCalledTimes(1);
    expect(capture.slot).toBe("key_next");
  });

  it("binds nothing when it is cancelled or the exporter stops", () => {
    for (const end of [captured({ cancelled: true }), { seq: 1, ...link("restarting") } as ExporterEvent]) {
      const { on, capture } = bench();
      capture.start("key_next");
      capture.onEvent(end);
      expect(capture.slot).toBeNull();
      expect(on.binding).not.toHaveBeenCalled();
    }
  });

  it("ignores a press nobody waits for", () => {
    const { on, capture } = bench();
    capture.onEvent(captured({ key: "F9" }));
    capture.cancel();
    expect(on.binding).not.toHaveBeenCalled();
  });

  it("ends and reports when the request fails", async () => {
    const failure = { code: "timeout", message: "The exporter did not answer." };
    const { api, on, capture } = bench(() => Promise.reject(failure));
    capture.start("key_next");
    await vi.waitFor(() => expect(on.error).toHaveBeenCalledWith(failure));
    expect(capture.slot).toBeNull();
    expect(api.cancelCapture).toHaveBeenCalled();
  });
});

const key = (code: string, repeat = false) => {
  const event = { code, repeat, preventDefault: vi.fn(), stopPropagation: vi.fn() };
  return event as typeof event & KeyboardEvent;
};
const blocked = (event: ReturnType<typeof key>) =>
  event.preventDefault.mock.calls.length === 1 && event.stopPropagation.mock.calls.length === 1;

describe("the window's keys", () => {
  it.each(["F5", "Enter"])("ignores %s from a key capture until it is released", (code) => {
    const { capture } = bench();
    capture.start("key_next");
    const down = key(code);
    capture.onKeyDown(down);
    capture.onEvent(captured({ key: code }));
    const repeat = key(code, true);
    const up = key(code);
    capture.onKeyDown(repeat);
    capture.onKeyUp(up);
    expect([down, repeat, up].map(blocked)).toEqual([true, true, true]);
    const next = key(code);
    capture.onKeyDown(next);
    expect(blocked(next)).toBe(false);
  });

  it("leaves them alone when no capture runs", () => {
    const { capture } = bench();
    const events = [key("F5"), key("F5", true), key("F5")];
    capture.onKeyDown(events[0]!);
    capture.onKeyDown(events[1]!);
    capture.onKeyUp(events[2]!);
    expect(events.map(blocked)).toEqual([false, false, false]);
  });
});
