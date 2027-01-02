import type { AppState } from "../state/reducer.ts";
import type { Port, SettingsPatch } from "../state/types.ts";
import { selectCls } from "./styles.ts";

export interface ViewProps {
  state: AppState;
  ports: Port[];
  onRefreshPorts: () => void;
  onSettings: (patch: SettingsPatch) => void;
}

/** What a session starts with does not change under it. */
export const canEditSession = (state: AppState) =>
  state.link === "running" && state.settings !== null && !state.session?.running;

export function PortSelect({
  label,
  state,
  ports,
  onRefreshPorts,
  onSettings,
}: ViewProps & { label: string }) {
  const port = state.settings?.port ?? "";
  const listed = port === "" || ports.some((item) => item.port === port);
  return (
    <label className="flex items-center gap-2">
      <span className="text-muted">{label}</span>
      <select
        className={selectCls}
        value={port}
        disabled={!canEditSession(state)}
        // Before the list opens: the dash may just have been plugged in.
        onPointerEnter={onRefreshPorts}
        onFocus={onRefreshPorts}
        onChange={(event) => onSettings({ port: event.target.value })}
      >
        <option value="">Choose a port</option>
        {!listed && <option value={port}>{port} (not found)</option>}
        {ports.map((item) => (
          <option key={item.port} value={item.port}>
            {item.description}
          </option>
        ))}
      </select>
    </label>
  );
}
