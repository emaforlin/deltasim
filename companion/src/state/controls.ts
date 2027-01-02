// What the Controls view needs besides drawing: when commands are allowed, what may be typed,
// and the capture of a key or a button.

import type { Api } from "../api.ts";
import type { AppState } from "./reducer.ts";
import type { Bindings, ExporterEvent } from "./types.ts";

/** `kConsoleSkinNameMax` of the exporter, in UTF-8 bytes. */
const SKIN_BYTES = 32;

/** Why the dash's commands cannot be sent, or null. */
export function commandsBlocked(state: AppState): string | null {
  if (state.link !== "running") return "The exporter is not running.";
  if (!state.session?.running) return "Start streaming to send commands.";
  // A reboot during the new image's self-test ("testing") rolls it back.
  if (state.firmwarePhase === "sending" || state.firmwarePhase === "testing") {
    return "The dash is updating its firmware.";
  }
  return null;
}

/** The old exporter window's validation of a typed skin name. */
export function checkSkin(text: string): { name: string; ok: boolean; error: string | null } {
  const name = text.replace(/^[ \t]+|[ \t]+$/g, "");
  const bytes = new TextEncoder().encode(name).length;
  return {
    name,
    ok: bytes > 0 && bytes <= SKIN_BYTES,
    error: bytes > SKIN_BYTES ? `At most ${SKIN_BYTES} bytes.` : null,
  };
}

export function pageIndex(text: string): number | null {
  if (!/^\d{1,3}$/.test(text)) return null;
  const index = Number(text);
  return index <= 255 ? index : null;
}

export type Slot = "key_next" | "key_prev" | "button_next" | "button_prev";

export const isKey = (slot: Slot) => slot === "key_next" || slot === "key_prev";

export const clearedBinding = (slot: Slot): Partial<Bindings> => ({ [slot]: isKey(slot) ? "" : 0 });

const block = (event: KeyboardEvent) => {
  event.preventDefault();
  event.stopPropagation();
};

/**
 * The exporter captures one press at a time and does not know what for; this does. The slot
 * is held until the exporter says how the capture ended, so its answer is never taken for
 * that of a later one.
 */
export class BindingCapture {
  slot: Slot | null = null;
  /** The codes of the keys whose events the window ignores, until they are released. */
  readonly #held = new Set<string>();
  readonly #api: Pick<Api, "capture" | "cancelCapture">;
  readonly #onSlot: (slot: Slot | null) => void;
  readonly #onBinding: (bindings: Partial<Bindings>) => void;
  readonly #onError: (error: unknown) => void;

  constructor(
    api: Pick<Api, "capture" | "cancelCapture">,
    on: {
      slot: (slot: Slot | null) => void;
      binding: (bindings: Partial<Bindings>) => void;
      error: (error: unknown) => void;
    },
  ) {
    this.#api = api;
    this.#onSlot = on.slot;
    this.#onBinding = on.binding;
    this.#onError = on.error;
  }

  start(slot: Slot) {
    if (this.slot) return;
    this.#set(slot);
    this.#api.capture(isKey(slot) ? "key" : "button").catch((error: unknown) => {
      this.#set(null);
      this.#api.cancelCapture().catch(() => {}); // it may have begun without an answer
      this.#onError(error);
    });
  }

  /** The slot goes when the `captured` event comes. */
  cancel() {
    if (this.slot) this.#api.cancelCapture().catch(this.#onError);
  }

  onEvent(event: ExporterEvent) {
    const slot = this.slot;
    if (!slot) return;
    if (event.event === "link" && event.status !== "running") this.#set(null);
    if (event.event !== "captured") return;
    this.#set(null);
    if (event.key) this.#onBinding({ [slot]: event.key });
    if (event.button) this.#onBinding({ [slot]: event.button, joystick: event.joystick });
  }

  /** The window gets the captured key as well: F5 would reload it, Enter press a button. */
  onKeyDown = (event: KeyboardEvent) => {
    if (this.slot && (isKey(this.slot) || event.repeat)) this.#held.add(event.code);
    else if (!event.repeat) this.#held.delete(event.code);
    if (this.#held.has(event.code)) block(event);
  };

  onKeyUp = (event: KeyboardEvent) => {
    if (this.#held.delete(event.code)) block(event);
  };

  #set(slot: Slot | null) {
    this.slot = slot;
    this.#onSlot(slot);
  }
}
