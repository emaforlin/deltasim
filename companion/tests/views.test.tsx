// The views as HTML, in each state.

import { renderToStaticMarkup } from "react-dom/server";
import { describe, expect, it } from "vitest";
import type { AppState } from "../src/state/reducer.ts";
import type { Port } from "../src/state/types.ts";
import { Dashboard } from "../src/ui/Dashboard.tsx";
import { SettingsView } from "../src/ui/SettingsView.tsx";
import { Sidebar } from "../src/ui/Sidebar.tsx";
import { StatusBar } from "../src/ui/StatusBar.tsx";
import { link, log, play, settings, state, telemetry } from "./events.ts";

const nothing = () => {};
const COM5: Port = { port: "COM5", description: "USB-SERIAL CH340 (COM5)" };

const dashboard = (now: AppState, ports = [COM5]) =>
  renderToStaticMarkup(
    <Dashboard state={now} ports={ports} busy={false} onRefreshPorts={nothing} onSettings={nothing} onToggleStreaming={nothing} />,
  );
const settingsView = (now: AppState) =>
  renderToStaticMarkup(
    <SettingsView state={now} ports={[COM5]} onRefreshPorts={nothing} onSettings={nothing} onChooseFile={nothing} onOpenLogs={nothing} />,
  );

const idle = play(link("running"), settings({ port: "COM5" }), state({ running: false, serial: "off", game: null, dash: null }));
const driving = play(link("running"), settings({ port: "COM5" }), state({ live: true }), telemetry(), log("hi"));

describe("the window", () => {
  it("has only the tabs that are built", () => {
    const html = renderToStaticMarkup(<Sidebar tab="dashboard" onTab={nothing} />);
    expect([...html.matchAll(/<\/svg>([^<]+)</g)].map((match) => match[1])).toEqual(["Dashboard", "Controls", "Settings"]);
  });

  it("says in the status bar that the exporter stopped", () => {
    const html = renderToStaticMarkup(<StatusBar state={play(link("running"), state(), link("restarting"))} />);
    expect(html).toContain("Exporter stopped, restarting…");
    expect(html).not.toContain("Dash connected");
  });
});

describe("Dashboard", () => {
  it("offers Start and the connection while stopped", () => {
    const html = dashboard(idle);
    expect(html).toContain(">Start</button>");
    expect(html).not.toContain('disabled=""');
    expect(html).toContain("USB-SERIAL CH340 (COM5)");
  });

  it("shows the telemetry and locks the connection while streaming", () => {
    const html = dashboard(driving);
    expect(html).toContain(">Stop</button>");
    for (const value of ["212", "5", "7450", "38.2 L", "1:48.311"]) expect(html).toContain(`>${value}</div>`);
    expect(html.match(/<select[^>]*disabled=""/g)).toHaveLength(2);
  });

  it("has the log collapsed", () => {
    expect(dashboard(driving)).toMatch(/<details(?![^>]*\bopen\b)/);
  });

  it("keeps showing a saved port that is not plugged in", () => {
    expect(dashboard(idle, [])).toContain("COM5 (not found)");
  });

  it("allows nothing without the exporter, and says why", () => {
    const html = dashboard(play(link("running"), settings(), link("failed", "Another version.")));
    expect(html).toContain("Another version.");
    expect(html).toMatch(/<button[^>]*disabled=""[^>]*>Start/);
  });
});

describe("Settings", () => {
  it("has the rows that are built", () => {
    const html = settingsView(play(link("running"), settings({ autostart_streaming: true, record_path: "C:\\a.trec" })));
    for (const text of ["Start streaming when the app opens", "Serial port", "Record telemetry to a file", "C:\\a.trec", "Open log folder"]) {
      expect(html).toContain(text);
    }
    expect(html).not.toMatch(/Start with Windows|tray|Version/);
    expect(html.match(/checked=""/g)).toHaveLength(1);
  });

  it("locks the port and the recording while streaming, not the startup", () => {
    const html = settingsView(driving);
    expect(html.match(/<input[^>]*disabled=""/g)).toHaveLength(1);
    expect(html).toMatch(/<select[^>]*disabled=""/);
  });
});
