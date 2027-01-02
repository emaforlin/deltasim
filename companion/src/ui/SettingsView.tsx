import type { ReactNode } from "react";
import { canEditSession, PortSelect, type ViewProps } from "./PortSelect.tsx";
import { btnCls, cardCls } from "./styles.ts";

const Section = ({ title, children }: { title: string; children: ReactNode }) => (
  <section className={`${cardCls} grid grid-cols-[8rem_1fr] gap-4`}>
    <h2 className="py-1 font-semibold">{title}</h2>
    <div className="flex min-w-0 flex-col items-start gap-3">{children}</div>
  </section>
);

function Check({
  label,
  checked,
  disabled,
  onChange,
}: {
  label: string;
  checked: boolean;
  disabled: boolean;
  onChange: (checked: boolean) => void;
}) {
  return (
    <label className="flex items-center gap-2 py-1">
      <input
        type="checkbox"
        className="h-4 w-4 accent-accent"
        checked={checked}
        disabled={disabled}
        onChange={(event) => onChange(event.target.checked)}
      />
      {label}
    </label>
  );
}

// Start with Windows, the tray (#234) and the app's version (#238) join when they are built.
export function SettingsView(
  props: ViewProps & { onChooseFile: () => void; onOpenLogs: () => void },
) {
  const { state, onSettings, onChooseFile, onOpenLogs } = props;
  const { settings } = state;
  const connected = state.link === "running" && settings !== null;
  const editable = canEditSession(state);
  const path = settings?.record_path ?? "";

  return (
    <div className="flex flex-col gap-3">
      <Section title="Startup">
        <Check
          label="Start streaming when the app opens"
          checked={settings?.autostart_streaming ?? false}
          disabled={!connected}
          onChange={(autostart_streaming) => onSettings({ autostart_streaming })}
        />
      </Section>
      <Section title="Advanced">
        <PortSelect label="Serial port" {...props} />
        <div className="flex max-w-full items-center gap-3">
          <Check
            label="Record telemetry to a file"
            checked={settings?.record_enabled ?? false}
            disabled={!editable}
            // There is nothing to record to before the first choice.
            onChange={(record_enabled) =>
              record_enabled && !path ? onChooseFile() : onSettings({ record_enabled })
            }
          />
          <button type="button" className={btnCls} disabled={!editable} onClick={onChooseFile}>
            Choose…
          </button>
          {path && (
            <span className="min-w-0 truncate text-muted" title={path}>
              {path}
            </span>
          )}
        </div>
        {state.session?.running && (
          <span className="text-xs text-muted">
            Stop streaming to change the port or the recording.
          </span>
        )}
        <button type="button" className={btnCls} onClick={onOpenLogs}>
          Open log folder
        </button>
      </Section>
    </div>
  );
}
