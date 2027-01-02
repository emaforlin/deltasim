# The Companion app

`companion/` is the Windows app a driver opens. It shows the dash's status, the telemetry and
the settings, and does none of the work: it runs `telemetry_exporter --ipc`, the only owner
of the serial port and of the games, and exchanges the messages of
[exporter-ipc.md](exporter-ipc.md) with it.

```
telemetry_exporter --ipc  ◂──stdin/stdout──▸  exporter-client (Rust)  ──events──▸  views (React)
                                                      ▴                               │
                                                      └──── src-tauri's commands ◂────┘
```

`exporter-client` does not know Tauri, so its tests run on any desktop, against a fake
exporter (`exporter-client/fake-exporter/`).

## The child process

The exporter is the `telemetry_exporter.exe` next to the app, or `DELTA_EXPORTER`. They must
come from the same commit: a `hello` with another `protocol` is an error that stops there.

After `hello` the client asks for the settings, again while the answer times out (the window
can do nothing without them; the log says so once), and starts streaming if
`autostart_streaming` is on. If the process ends, or says no `hello` within 10 s, it is started again after 1, 2,
5, 10 and then every 30 s; one that lived for 60 s starts the waits over. A new process
streams again if the last one was asked to.

On exit the client sends `quit`, closes stdin and waits. It kills the process after 5 s, but
never while it sends a firmware image. If the app itself dies, its end of stdin closes, which
the exporter takes as `quit`: no orphan is left, and a transfer still runs to its end.

## Events

The views listen to one Tauri event, `exporter`. Its payload is the exporter's message plus
`seq`, a number that grows by one; a `log` also gets `time`. The client adds two:

| `event` | Members |
|---|---|
| `link` | `status`: `starting`, `running`, `restarting`, `failed` (not tried again) or `ended`; `message`: why, or null |
| `start_error` | `message`: why a session the client started on its own (at launch or after a restart) did not start; null once one starts |

A window listens first and then asks for a snapshot: the last event of each kind, the last
500 log lines and the `seq` they reach. Events up to that number are repeats. `state`,
`telemetry`, `firmware` and `progress` are forgotten when the process that sent them ends.

## Key and button bindings

The exporter reads the keyboard and the wheels, so it captures the press (`capture`); it does
not know which binding the press is for, and the window does. One capture runs at a time: the
window holds the binding until the exporter's `captured` says how it ended, Cancel included, so
the end of one capture is never taken for that of the next. Only a live `captured` changes a
setting, not the one a snapshot keeps. The captured key reaches the window too, which ignores
it until it is released: F5 would reload the window, and a held Enter would press Change again.

## Files

- The settings are the exporter's `exporter.json`. The Companion keeps none of its own. A
  change the exporter could not save (`save_failed`) stays in its memory and applies at the
  next `start`, so the client asks for the settings again and the window shows those.
- `companion.log`, and `companion.1.log` to `companion.4.log`, 1 MB each, in
  `%LOCALAPPDATA%\com.e22labs.deltacompanion\logs`: the exporter's `log` events and stderr,
  its restarts and its exit codes.
- The exporter empties the recording file on every `start`. Before one, the client renames an
  existing recording to `<name>-<date>.trec`. If it can't, it does not start the session.

## Decisions

| Decision | Why, and what was not done |
|---|---|
| The port is chosen by hand | Finding the dash by itself is #229. An empty port means "send nothing" today, so the list says "Choose a port", not "Automatic". |
| No Windows job object that kills the child with the app | It would cut a firmware transfer if the app crashed. The closed stdin ends the exporter anyway. |
| The views call a few named commands | One that passed any JSON on would let the page send a firmware file or any console line. The dash's commands are a closed list, `DashCommand`, which Rust turns into console lines. |
| The dash's commands are also blocked during the new firmware's self-test | A reboot then rolls the update back. The exporter would still send it. |
| The port, the game and the recording are locked while streaming | They apply at the next `start`, so a change would seem to do nothing. |
