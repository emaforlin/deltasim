import { useCallback, useEffect, useReducer, useState } from "react";
import { api, errorMessage, subscribe } from "./api.ts";
import { BindingCapture, type Slot } from "./state/controls.ts";
import { initialState, reducer } from "./state/reducer.ts";
import type { Joystick, Port } from "./state/types.ts";
import { ControlsView } from "./ui/ControlsView.tsx";
import { Dashboard } from "./ui/Dashboard.tsx";
import { SettingsView } from "./ui/SettingsView.tsx";
import { Sidebar, type Tab } from "./ui/Sidebar.tsx";
import { StatusBar } from "./ui/StatusBar.tsx";

export function App() {
  const [state, dispatch] = useReducer(reducer, initialState);
  const [tab, setTab] = useState<Tab>("dashboard");
  const [ports, setPorts] = useState<Port[]>([]);
  const [error, setError] = useState<string | null>(null);
  const [busy, setBusy] = useState(false);
  const [joysticks, setJoysticks] = useState<Joystick[]>([]);
  const [capturing, setCapturing] = useState<Slot | null>(null);
  const [capture] = useState(
    () =>
      new BindingCapture(api, {
        slot: setCapturing,
        binding: (bindings) => {
          api.setSettings({ bindings }).catch((failure: unknown) => setError(errorMessage(failure)));
        },
        error: (failure) => setError(errorMessage(failure)),
      }),
  );

  useEffect(
    () =>
      subscribe(
        (event) => {
          dispatch({ type: "event", event });
          // Live events only: the snapshot keeps the last `captured`, which is applied once.
          capture.onEvent(event);
        },
        (snapshot) => dispatch({ type: "snapshot", snapshot }),
        (failure) => setError(errorMessage(failure)),
      ),
    [capture],
  );

  useEffect(() => {
    // Before anything in the page sees them.
    window.addEventListener("keydown", capture.onKeyDown, { capture: true });
    window.addEventListener("keyup", capture.onKeyUp, { capture: true });
    return () => {
      window.removeEventListener("keydown", capture.onKeyDown, { capture: true });
      window.removeEventListener("keyup", capture.onKeyUp, { capture: true });
    };
  }, [capture]);

  const connected = state.link === "running";
  const refreshPorts = useCallback(() => {
    // The list in hand is good enough when it fails; the link's state is shown anyway.
    api.listPorts().then(setPorts, () => {});
  }, []);
  const refreshJoysticks = useCallback(() => {
    api.listJoysticks().then(setJoysticks, () => {});
  }, []);
  useEffect(() => {
    if (!connected) return;
    refreshPorts();
    refreshJoysticks();
    // Ends a capture left from before a reload of the window.
    api.cancelCapture().catch(() => {});
  }, [connected, refreshPorts, refreshJoysticks]);

  /** Runs a command and shows why it failed. */
  const run = (command: Promise<void>) => {
    setError(null);
    command.catch((failure: unknown) => setError(errorMessage(failure)));
  };

  const toggleStreaming = async () => {
    setBusy(true);
    dispatch({ type: "start_error", message: null });
    try {
      await (state.session?.running ? api.stopStreaming() : api.startStreaming());
    } catch (failure) {
      dispatch({ type: "start_error", message: errorMessage(failure) });
    } finally {
      setBusy(false);
    }
  };

  const startCapture = (slot: Slot) => {
    setError(null);
    refreshJoysticks();
    capture.start(slot);
  };

  const changeTab = (next: Tab) => {
    capture.cancel();
    setTab(next);
  };

  const view = {
    state,
    ports,
    onRefreshPorts: refreshPorts,
    onSettings: (patch: Parameters<typeof api.setSettings>[0]) => run(api.setSettings(patch)),
  };

  return (
    <div className="flex h-full flex-col text-sm">
      <StatusBar state={state} />
      <div className="flex min-h-0 flex-1">
        <Sidebar tab={tab} onTab={changeTab} />
        <main className="min-w-0 flex-1 overflow-y-auto p-4">
          {error && (
            <p role="alert" className="mb-3 rounded-md bg-danger/10 px-3 py-2 text-danger-ink">
              {error}
            </p>
          )}
          {tab === "dashboard" && (
            <Dashboard {...view} busy={busy} onToggleStreaming={() => void toggleStreaming()} />
          )}
          {tab === "controls" && (
            <ControlsView
              state={state}
              joysticks={joysticks}
              capturing={capturing}
              onRefreshJoysticks={refreshJoysticks}
              onCapture={startCapture}
              onCancelCapture={() => capture.cancel()}
              onBindings={(bindings) => view.onSettings({ bindings })}
              onSend={(command) => run(api.send(command))}
            />
          )}
          {tab === "settings" && (
            <SettingsView
              {...view}
              onChooseFile={() => run(api.chooseRecordFile(state.settings?.record_path ?? ""))}
              onOpenLogs={() => run(api.openLogFolder())}
            />
          )}
        </main>
      </div>
    </div>
  );
}
