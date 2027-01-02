// The Controls view: what it allows, what it sends and what it draws.

import type { ComponentProps } from "react";
import { renderToStaticMarkup } from "react-dom/server";
import { describe, expect, it, vi } from "vitest";
import {
  BindingCapture,
  checkSkin,
  clearedBinding,
  commandsBlocked,
  pageIndex,
  type Slot,
} from "../src/state/controls.ts";
import type { Bindings, DashCommand, ExporterEvent } from "../src/state/types.ts";
import { BindingsCard, CommandsCard, ControlsView } from "../src/ui/ControlsView.tsx";
import { firmware, link, play, settings, state } from "./events.ts";
import { press } from "./press.ts";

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

const nothing = () => {};

function commands(changes: Partial<ComponentProps<typeof CommandsCard>> = {}) {
  const spies = { onPage: vi.fn(), onSkin: vi.fn(), onAskReboot: vi.fn(), onSend: vi.fn() };
  const props = {
    state: play(...streaming, settings()),
    page: "0",
    skin: "gt3",
    askingReboot: false,
    ...spies,
    ...changes,
  };
  return { ...spies, view: CommandsCard(props), html: renderToStaticMarkup(<CommandsCard {...props} />) };
}

/** Every button, input and select, as HTML. */
const controls = (html: string) => html.match(/<(button|input|select)\b[^>]*>/g) ?? [];

describe("the Dash card", () => {
  it.each<[string, DashCommand]>([
    ["< Prev", { do: "previous_page" }],
    ["Next >", { do: "next_page" }],
    ["Go", { do: "page", index: 7 }],
    ["Apply", { do: "skin", name: "gt3" }],
    ["Reload", { do: "reload_skin" }],
    ["On", { do: "backlight", on: true }],
    ["Off", { do: "backlight", on: false }],
    ["Show", { do: "overlay", mode: "show" }],
    ["Hide", { do: "overlay", mode: "hide" }],
    ["Toggle", { do: "overlay", mode: "toggle" }],
  ])("sends its command for %s", (name, command) => {
    const { view, onSend } = commands({ page: "7" });
    press(view, name);
    expect(onSend.mock.calls).toEqual([[command]]);
  });

  it("only asks with Reboot dash…, and reboots from the dialog", () => {
    const first = commands();
    press(first.view, "Reboot dash…");
    expect(first.onAskReboot).toHaveBeenCalledWith(true);
    expect(first.onSend).not.toHaveBeenCalled();
    expect(first.html).not.toContain("<dialog");

    const asking = commands({ askingReboot: true });
    expect(asking.html).toContain("Reboot the dash?");
    expect(asking.html.indexOf(">Cancel<")).toBeLessThan(asking.html.indexOf(">Reboot<"));
    press(asking.view, "Cancel");
    expect(asking.onSend).not.toHaveBeenCalled();
    press(asking.view, "Reboot");
    expect(asking.onSend.mock.calls).toEqual([[{ do: "reboot" }]]);
    expect(asking.onAskReboot).toHaveBeenLastCalledWith(false);
  });

  it("applies the trimmed name and puts it back in the box", () => {
    const { view, onSkin, onSend } = commands({ skin: "  rally \t" });
    press(view, "Apply");
    expect(onSkin).toHaveBeenCalledWith("rally");
    expect(onSend).toHaveBeenCalledWith({ do: "skin", name: "rally" });
  });

  it("does not apply a name that is empty or too long, and says the limit", () => {
    expect(() => press(commands({ skin: " " }).view, "Apply")).toThrow("disabled");
    const long = commands({ skin: "ñ".repeat(17) });
    expect(() => press(long.view, "Apply")).toThrow("disabled");
    expect(long.html).toContain("At most 32 bytes.");
    expect(commands({ skin: "a".repeat(32) }).html).not.toContain("At most");
  });

  it("does not go to a page that is not one", () => {
    expect(() => press(commands({ page: "256" }).view, "Go")).toThrow("disabled");
  });

  it("lists the recent skins", () => {
    const recent = commands({ state: play(...streaming, settings({ recent_skins: ["gt3", "rally"] })) });
    expect(recent.html).toContain('<option value="gt3">gt3</option><option value="rally">rally</option>');
    expect(commands().html).toContain("No skins used yet");
  });

  it.each([
    ["The exporter is not running.", play(...streaming, settings(), link("restarting"))],
    ["Start streaming to send commands.", play(link("running"), settings(), state({ running: false }))],
    ["The dash is updating its firmware.", play(...streaming, settings(), firmware("sending"))],
    ["The dash is updating its firmware.", play(...streaming, settings(), firmware("testing"))],
  ])("disables everything and says %s", (reason, now) => {
    const { html } = commands({ state: now });
    expect(html).toContain(reason);
    expect(controls(html).length).toBeGreaterThan(10);
    for (const control of controls(html)) expect(control).toContain('disabled=""');
    expect(html).not.toContain("commands do not reach it");
  });

  it("stays enabled without a connected dash, with a note", () => {
    const { html } = commands({ state: play(link("running"), settings(), state({ serial: "lost" })) });
    expect(html).toContain("The dash is not connected: commands do not reach it.");
    for (const control of controls(html)) expect(control).not.toContain('disabled=""');
    expect(commands().html).not.toContain("not connected");
  });
});

const BOUND: Bindings = { key_next: "F9", key_prev: "F8", button_next: 5, button_prev: 6, joystick: 1 };
const WHEEL = [{ id: 1, name: "Wheel" }];

function buttonsCard(
  changes: Partial<Bindings> = {},
  props: Partial<ComponentProps<typeof BindingsCard>> = {},
) {
  const spies = { onRefreshJoysticks: vi.fn(), onCapture: vi.fn(), onCancelCapture: vi.fn(), onBindings: vi.fn() };
  const all = {
    state: play(link("running"), settings({ bindings: { ...BOUND, ...changes } })),
    joysticks: WHEEL,
    capturing: null,
    ...spies,
    ...props,
  };
  return { ...spies, view: BindingsCard(all), html: renderToStaticMarkup(<BindingsCard {...all} />) };
}

describe("the wheel and keyboard buttons card", () => {
  it.each<[number, Slot, object]>([
    [0, "key_next", { key_next: "" }],
    [1, "key_prev", { key_prev: "" }],
    [2, "button_next", { button_next: 0 }],
    [3, "button_prev", { button_prev: 0 }],
  ])("captures and clears row %i", (row, slot, patch) => {
    const card = buttonsCard();
    press(card.view, "Change", row);
    expect(card.onCapture.mock.calls).toEqual([[slot]]);
    press(card.view, "Clear", row);
    expect(card.onBindings.mock.calls).toEqual([[patch]]);
  });

  it("shows the values, or none, without streaming", () => {
    const { html } = buttonsCard({ key_prev: "", button_prev: 0 });
    expect(html).toContain(">F9<");
    expect(html).toContain(">5<");
    expect(html.match(/>none</g)).toHaveLength(2);
    expect(html).toContain("1: Wheel");
    expect(html).not.toContain('disabled=""');
  });

  it("allows nothing without the exporter", () => {
    const { html } = buttonsCard({}, { state: play(link("running"), settings(), link("failed")) });
    for (const control of controls(html)) expect(control).toContain('disabled=""');
  });

  it("waits for a press with only Cancel enabled", () => {
    const card = buttonsCard({}, { capturing: "key_prev" });
    expect(card.html).toContain("Press a key (Esc cancels)");
    const enabled = controls(card.html).filter((control) => !control.includes('disabled=""'));
    expect(enabled).toHaveLength(1);
    press(card.view, "Cancel");
    expect(card.onCancelCapture).toHaveBeenCalledOnce();
  });

  it("asks for a button, or says there is no joystick", () => {
    expect(buttonsCard({}, { capturing: "button_next" }).html).toContain("Press a button");
    expect(buttonsCard({}, { capturing: "button_next", joysticks: [] }).html).toContain("No joystick connected");
  });

  it("keeps showing a saved joystick that is not plugged in", () => {
    expect(buttonsCard({}, { joysticks: [] }).html).toContain("Joystick 1 (not connected)");
    expect(buttonsCard().html).not.toContain("(not connected)");
    expect(buttonsCard({ joystick: -1 }, { joysticks: [] }).html).not.toContain("(not connected)");
  });

  it("warns about the same key or button in both directions", () => {
    expect(buttonsCard().html).not.toContain("use the same");
    expect(buttonsCard({ key_prev: "F9" }).html).toContain("Next and previous use the same key.");
    expect(buttonsCard({ button_prev: 5 }).html).toContain("Next and previous use the same button.");
    const none = buttonsCard({ key_next: "", key_prev: "", button_next: 0, button_prev: 0 });
    expect(none.html).not.toContain("use the same");
  });
});

describe("the Controls view", () => {
  it("starts with page 0 and the most recent skin", () => {
    const html = renderToStaticMarkup(
      <ControlsView
        state={play(...streaming, settings({ recent_skins: ["rally", "gt3"] }))}
        joysticks={[]}
        capturing={null}
        onRefreshJoysticks={nothing}
        onCapture={nothing}
        onCancelCapture={nothing}
        onBindings={nothing}
        onSend={nothing}
      />,
    );
    expect(html).toMatch(/<input[^>]*value="0"/);
    expect(html).toMatch(/<input[^>]*value="rally"/);
  });
});
