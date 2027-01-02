import { useCallback, useEffect, useReducer, useState } from "react";
import { api, errorMessage, subscribe } from "./api.ts";
import { initialState, reducer } from "./state/reducer.ts";
import type { Port } from "./state/types.ts";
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

  useEffect(
    () =>
      subscribe(
        (event) => dispatch({ type: "event", event }),
        (snapshot) => dispatch({ type: "snapshot", snapshot }),
        (failure) => setError(errorMessage(failure)),
      ),
    [],
  );

  const connected = state.link === "running";
  const refreshPorts = useCallback(() => {
    // The list in hand is good enough when it fails; the link's state is shown anyway.
    api.listPorts().then(setPorts, () => {});
  }, []);
  useEffect(() => {
    if (connected) refreshPorts();
  }, [connected, refreshPorts]);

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
        <Sidebar tab={tab} onTab={setTab} />
        <main className="min-w-0 flex-1 overflow-y-auto p-4">
          {error && (
            <p role="alert" className="mb-3 rounded-md bg-danger/10 px-3 py-2 text-danger-ink">
              {error}
            </p>
          )}
          {tab === "dashboard" ? (
            <Dashboard {...view} busy={busy} onToggleStreaming={() => void toggleStreaming()} />
          ) : (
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
