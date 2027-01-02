import type { ReactNode } from "react";
import {
  dashStatus,
  formatFuel,
  formatGear,
  formatLap,
  formatWhole,
  gameOptions,
  gameStatus,
  linkStatus,
  type Status,
} from "../state/format.ts";
import { LogPanel } from "./LogPanel.tsx";
import { canEditSession, PortSelect, type ViewProps } from "./PortSelect.tsx";
import { Dot } from "./StatusBar.tsx";
import { btnCls, cardCls, primaryBtnCls, selectCls } from "./styles.ts";

function Card({ name, children }: { name: string; children: ReactNode }) {
  return (
    <div className={`${cardCls} flex min-h-15 items-center justify-between gap-2`}>
      <span className="text-muted">{name}</span>
      {children}
    </div>
  );
}

const StatusText = ({ status }: { status: Status }) => (
  <span className="flex items-center gap-2 font-medium">
    <Dot tone={status.tone} />
    {status.card}
  </span>
);

const Value = ({ name, children }: { name: string; children: ReactNode }) => (
  <div className={cardCls}>
    <div className="text-xs text-muted">{name}</div>
    <div className="mt-1 text-2xl font-semibold tabular-nums">{children}</div>
  </div>
);

export function Dashboard(
  props: ViewProps & { busy: boolean; onToggleStreaming: () => void },
) {
  const { state, busy, onSettings, onToggleStreaming } = props;
  const { settings, telemetry, startError } = state;
  const running = state.session?.running ?? false;
  const link = linkStatus(state);
  const message = state.linkMessage ?? startError;
  const editable = canEditSession(state);

  return (
    <div className="flex flex-col gap-3">
      {message && (
        <p role="alert" className="rounded-md bg-danger/10 px-3 py-2 text-danger-ink">
          {message}
        </p>
      )}
      <div className="grid grid-cols-3 gap-3">
        <Card name="Dash">
          <StatusText status={link ?? dashStatus(state)} />
        </Card>
        <Card name="Game">
          <StatusText status={link ?? gameStatus(state)} />
        </Card>
        <Card name="Streaming">
          <button
            type="button"
            className={`${running ? btnCls : primaryBtnCls} w-24`}
            disabled={busy || link !== null || settings === null}
            onClick={onToggleStreaming}
          >
            {running ? "Stop" : "Start"}
          </button>
        </Card>
      </div>

      <section className={`${cardCls} flex flex-wrap items-center gap-x-6 gap-y-2`}>
        <h2 className="font-semibold">Connection</h2>
        <label className="flex items-center gap-2">
          <span className="text-muted">Game</span>
          <select
            className={selectCls}
            value={settings?.game ?? "auto"}
            disabled={!editable}
            onChange={(event) => onSettings({ game: event.target.value })}
          >
            {gameOptions.map(({ value, label }) => (
              <option key={value} value={value}>
                {label}
              </option>
            ))}
          </select>
        </label>
        <PortSelect label="Dash" {...props} />
        {running && <span className="text-xs text-muted">Stop streaming to change these.</span>}
      </section>

      <div className="grid grid-cols-5 gap-3">
        <Value name="Speed">{formatWhole(telemetry?.speed)}</Value>
        <Value name="Gear">{formatGear(telemetry?.gear)}</Value>
        <Value name="RPM">{formatWhole(telemetry?.rpm)}</Value>
        <Value name="Fuel">{formatFuel(telemetry?.fuel)}</Value>
        <Value name="Lap">{formatLap(telemetry?.lap_time_ms)}</Value>
      </div>

      <LogPanel lines={state.log} />
    </div>
  );
}
