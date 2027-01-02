import { useState, type ReactNode } from "react";
import { checkSkin, clearedBinding, commandsBlocked, isKey, pageIndex, type Slot } from "../state/controls.ts";
import type { AppState } from "../state/reducer.ts";
import type { Bindings, DashCommand, Joystick } from "../state/types.ts";
import { btnCls, cardCls, inputCls, selectCls } from "./styles.ts";

const Row = ({ name, title, children }: { name: string; title?: string; children: ReactNode }) => (
  <div className="flex items-start gap-3" title={title}>
    <span className="w-28 shrink-0 py-1.5 text-muted">{name}</span>
    <div className="flex min-w-0 flex-1 flex-wrap items-center gap-2">{children}</div>
  </div>
);

interface CommandsProps {
  state: AppState;
  /** What is typed in the boxes. */
  page: string;
  skin: string;
  askingReboot: boolean;
  onPage: (page: string) => void;
  onSkin: (skin: string) => void;
  onAskReboot: (asking: boolean) => void;
  onSend: (command: DashCommand) => void;
}

export function CommandsCard({
  state,
  page,
  skin,
  askingReboot,
  onPage,
  onSkin,
  onAskReboot,
  onSend,
}: CommandsProps) {
  const blocked = commandsBlocked(state);
  const disabled = blocked !== null;
  const index = pageIndex(page);
  const typed = checkSkin(skin);
  const recent = state.settings?.recent_skins ?? [];

  const button = (label: string, command: DashCommand) => (
    <button type="button" className={btnCls} disabled={disabled} onClick={() => onSend(command)}>
      {label}
    </button>
  );

  return (
    <section className={`${cardCls} flex flex-col gap-3`}>
      <h2 className="font-semibold">Dash</h2>
      {blocked && <p className="text-muted">{blocked}</p>}
      {!blocked && state.session?.serial !== "open" && (
        <p className="text-warn">The dash is not connected: commands do not reach it.</p>
      )}
      <Row name="Page">
        {button("< Prev", { do: "previous_page" })}
        {button("Next >", { do: "next_page" })}
        <form
          className="flex items-center gap-2"
          onSubmit={(event) => {
            event.preventDefault();
            if (!disabled && index !== null) onSend({ do: "page", index });
          }}
        >
          <label className="ml-2 flex items-center gap-2">
            <span className="text-muted">Page #</span>
            <input
              className={`${inputCls} w-16`}
              inputMode="numeric"
              value={page}
              disabled={disabled}
              onChange={(event) => onPage(event.target.value)}
            />
          </label>
          <button type="submit" className={btnCls} disabled={disabled || index === null}>
            Go
          </button>
        </form>
      </Row>
      <Row name="Skin">
        <form
          className="flex min-w-64 flex-1 items-center gap-2"
          onSubmit={(event) => {
            event.preventDefault();
            if (disabled || !typed.ok) return;
            onSkin(typed.name);
            onSend({ do: "skin", name: typed.name });
          }}
        >
          <input
            className={`${inputCls} min-w-0 flex-1`}
            aria-label="Skin name"
            placeholder="skin name"
            value={skin}
            disabled={disabled}
            onChange={(event) => onSkin(event.target.value)}
          />
          {/* Always shows nothing: picking fills the box. */}
          <select
            className={`${selectCls} w-8 px-1!`}
            aria-label="Recent skins"
            value=""
            disabled={disabled}
            onChange={(event) => onSkin(event.target.value)}
          >
            <option value="" />
            {recent.length === 0 && <option disabled>No skins used yet</option>}
            {recent.map((name) => (
              <option key={name} value={name}>
                {name}
              </option>
            ))}
          </select>
          <button type="submit" className={btnCls} disabled={disabled || !typed.ok}>
            Apply
          </button>
        </form>
        {button("Reload", { do: "reload_skin" })}
        {typed.error && <p className="w-full text-danger-ink">{typed.error}</p>}
      </Row>
      <Row name="Backlight">
        {button("On", { do: "backlight", on: true })}
        {button("Off", { do: "backlight", on: false })}
      </Row>
      <Row name="Debug overlay" title="Only firmware built with CONFIG_RENDER_ENGINE_DEBUG has one.">
        {button("Show", { do: "overlay", mode: "show" })}
        {button("Hide", { do: "overlay", mode: "hide" })}
        {button("Toggle", { do: "overlay", mode: "toggle" })}
      </Row>
      <div>
        <button type="button" className={btnCls} disabled={disabled} onClick={() => onAskReboot(true)}>
          Reboot dash…
        </button>
      </div>
      {askingReboot && (
        <dialog
          ref={(dialog) => {
            if (dialog && !dialog.open) dialog.showModal();
          }}
          onClose={() => onAskReboot(false)}
          className="m-auto max-w-sm rounded-lg border border-line bg-panel px-5 py-4 text-ink backdrop:bg-black/60"
        >
          <h3 className="font-semibold">Reboot the dash?</h3>
          <p className="mt-2 text-muted">The dash restarts and comes back with the skin it boots into.</p>
          <div className="mt-4 flex justify-end gap-2">
            {/* First, so that it has the focus. */}
            <button type="button" className={btnCls} onClick={() => onAskReboot(false)}>
              Cancel
            </button>
            <button
              type="button"
              className={btnCls}
              disabled={disabled}
              onClick={() => {
                onSend({ do: "reboot" });
                onAskReboot(false);
              }}
            >
              Reboot
            </button>
          </div>
        </dialog>
      )}
    </section>
  );
}

const SLOTS: { slot: Slot; name: string }[] = [
  { slot: "key_next", name: "Next key" },
  { slot: "key_prev", name: "Previous key" },
  { slot: "button_next", name: "Next button" },
  { slot: "button_prev", name: "Previous button" },
];

interface BindingsProps {
  state: AppState;
  joysticks: Joystick[];
  /** The binding that waits for a press. */
  capturing: Slot | null;
  onRefreshJoysticks: () => void;
  onCapture: (slot: Slot) => void;
  onCancelCapture: () => void;
  onBindings: (bindings: Partial<Bindings>) => void;
}

export function BindingsCard({
  state,
  joysticks,
  capturing,
  onRefreshJoysticks,
  onCapture,
  onCancelCapture,
  onBindings,
}: BindingsProps) {
  const bindings = state.settings?.bindings;
  // Streaming or not, updating or not: they are the exporter's settings.
  const enabled = state.link === "running" && bindings !== undefined;
  const joystick = bindings?.joystick ?? -1;
  const listed = joystick < 0 || joysticks.some((item) => item.id === joystick);

  const prompt = (slot: Slot) => {
    if (isKey(slot)) return "Press a key (Esc cancels)";
    return joysticks.length > 0 ? "Press a button" : "No joystick connected";
  };

  return (
    <section className={`${cardCls} flex flex-col gap-3`}>
      <h2 className="font-semibold">Wheel and keyboard buttons</h2>
      <select
        className={selectCls}
        aria-label="Joystick"
        value={joystick}
        disabled={!enabled || capturing !== null}
        // Before the list opens: the wheel may just have been plugged in.
        onPointerEnter={onRefreshJoysticks}
        onFocus={onRefreshJoysticks}
        onChange={(event) => onBindings({ joystick: Number(event.target.value) })}
      >
        <option value={-1}>First joystick</option>
        {!listed && <option value={joystick}>Joystick {joystick} (not connected)</option>}
        {joysticks.map((item) => (
          <option key={item.id} value={item.id}>
            {`${item.id}: ${item.name}`}
          </option>
        ))}
      </select>
      {SLOTS.map(({ slot, name }) => (
        <div key={slot} className="flex items-center gap-2">
          <span className="w-28 shrink-0 text-muted">{name}</span>
          <span className="min-w-0 flex-1">
            {capturing === slot ? (
              <span className="text-accent">{prompt(slot)}</span>
            ) : (
              bindings?.[slot] || "none"
            )}
          </span>
          {capturing === slot ? (
            <button type="button" className={btnCls} disabled={!enabled} onClick={onCancelCapture}>
              Cancel
            </button>
          ) : (
            <button
              type="button"
              className={btnCls}
              disabled={!enabled || capturing !== null}
              onClick={() => onCapture(slot)}
            >
              Change
            </button>
          )}
          <button
            type="button"
            className={btnCls}
            disabled={!enabled || capturing !== null}
            onClick={() => onBindings(clearedBinding(slot))}
          >
            Clear
          </button>
        </div>
      ))}
      {bindings?.key_next && bindings.key_next === bindings.key_prev && (
        <p className="text-warn">Next and previous use the same key.</p>
      )}
      {!!bindings?.button_next && bindings.button_next === bindings.button_prev && (
        <p className="text-warn">Next and previous use the same button.</p>
      )}
    </section>
  );
}

export function ControlsView({
  onSend,
  ...bindings
}: BindingsProps & { onSend: (command: DashCommand) => void }) {
  const { state } = bindings;
  const [page, setPage] = useState("0");
  // null until something is typed or picked: the most recent skin.
  const [skin, setSkin] = useState<string | null>(null);
  const [askingReboot, setAskingReboot] = useState(false);

  return (
    <div className="grid grid-cols-1 items-start gap-3 lg:grid-cols-2">
      <CommandsCard
        state={state}
        page={page}
        skin={skin ?? state.settings?.recent_skins[0] ?? ""}
        askingReboot={askingReboot}
        onPage={setPage}
        onSkin={setSkin}
        onAskReboot={setAskingReboot}
        onSend={onSend}
      />
      <BindingsCard {...bindings} />
    </div>
  );
}
