# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this directory.

## Project Overview

A Windows-only C++20 application that reads telemetry data from simracing games via shared memory and transmits it over a serial port using a custom binary protocol. Part of the SimRacing_Dash monorepo.

## Build

```bash
# From repo root (Windows):
make config-exporter
make build-exporter

# Or directly:
cmake -S telemetry_exporter -B build-exporter
cmake --build build-exporter
```

> This project uses Windows shared memory APIs (`OpenFileMappingW`, `MapViewOfFile`) and will not compile on non-Windows platforms.

## Shared Protocol

`telemetry_protocol.h` lives in `fw/components/telemetry/` and is shared with the firmware and simulation. The exporter references it via CMake — there is no local copy. Any protocol changes are a single commit.

## Code Conventions

- Follows [Google C++ Style Guide](https://google.github.io/styleguide/cppguide.html)
- `.clang-format` is configured with `BasedOnStyle: Google`, `IndentWidth: 4`, `ColumnLimit: 120`
- C++20 standard

## Architecture

Data flows through a pipeline of four layers:

```text
Game (shared memory)
  └─▶ IGameProvider::Poll()       — reads raw game structs, writes NormalizedTelemetry
        └─▶ TelemetryProvider::Tick()  — poll → curate → pack → send
              ├─▶ TelemetryPacker      — curates NormalizedTelemetry into protocol structs,
              │                          frames them as binary packets (header + CRC-8/MAXIM)
              └─▶ Serial               — writes raw bytes to a COM port
```

`main.cpp` is only the CLI: it maps flags onto an `ExporterConfig`
(`core/exporter_config.h`) and runs an `ExporterSession`. Keep behaviour out of
it, so the CLI and the GUI (#56) stay the same program.

`main.cpp` is only the CLI: it maps flags onto an `ExporterConfig`
(`core/exporter_config.h`) and runs an `ExporterSession`. Keep behaviour out of
it, so the CLI and the GUI (#56) stay the same program.

### Key abstractions

- **`ExporterSession`** (`session/exporter_session.h`) — one run: picks the provider, opens the recorder and serial port, builds the screen bindings, and on each `Tick()` polls the bindings and runs `TelemetryProvider::Tick()`. `Send()` is the one path every dash command takes (3× with one seq). Not thread-safe. Status lines go through a `LogSink` (`core/log_sink.h`); the CLI's prints them.
- **`SessionRunner`** (`session/session_runner.h`) — runs an `ExporterSession` on a worker thread every 16 ms, with a locked command queue and a `SessionStatus` snapshot, for the GUI.
- **`SavedConfig`** (`config/config_file.h`) — the GUI's settings as JSON at `%APPDATA%\SimRacingDash\exporter.json`: an `ExporterConfig` plus recent skins, autostart and window placement. Loading never fails (bad fields fall back to defaults with a warning); saving is tmp + rename. The CLI does not read it. Platform-free except `DefaultConfigPath()`; tested in `tests/exporter/test_config_file.cpp`. Uses cJSON, fetched in `CMakeLists.txt` and built static.
- **`gui/`** — `telemetry_exporter_gui` (#56): Dear ImGui (FetchContent, v1.92) on SDL2's renderer, SDL2 static from vcpkg (`SDL2_DIR`), built only when `EXPORTER_BUILD_GUI` is ON and SDL2 is found. The exe is WIN32 subsystem and linked `-static`. `main_gui.cpp` owns the window, frame pacing (vsync focused, ~10 fps unfocused, ~4 fps minimised), DPI and the single-instance mutex. `GuiApp` (`gui_app.{h,cpp}`) draws everything and talks to the session only through `SessionRunner` (commands in, status out) and `LogBuffer` (log lines out). `LogBuffer` and `RateMeter` are platform-free and tested on the host. Draw no ImGui from the worker thread, and keep `<windows.h>` out of `gui_app.cpp` (the Save As dialog is in `file_dialog.cpp`).
- **`platform/devices.h`** — the Windows calls behind the GUI's pickers: `ListComPorts()` (SetupAPI, with Device Manager's names), `ListJoysticks()`, and `KeyCapture` / `ButtonCapture` ("press the key / button you want"). Their platform-free half is `input/capture_detector.h`, tested in `tests/exporter/test_capture_detector.cpp`.
- **`IGameProvider`** (`game_provider/game_provider.h`) — interface all game adapters implement: `Connect()`, `Poll(NormalizedTelemetry&)`, `Name()`.
- **`NormalizedTelemetry`** (`core/normalized_telemetry.h`) — the canonical in-process telemetry struct shared between all layers.
- **`TelemetryProvider`** (`telemetry_provider/`) — the main loop driver; calls `Tick()` at ~60 Hz.
- **`TelemetryPacker`** (`telemetry_packer/`) — stateless helpers that curate `NormalizedTelemetry` into protocol payloads, then frame them with a 4-byte header and CRC-8 trailer.
- **`ACCProvider`** (`acc_provider/`) — concrete `IGameProvider` for Assetto Corsa Competizione; three fixed structs read via `SharedMemReader<T>` (`utils/shmem_reader.cpp`).
- **`IRacingProvider`** (`iracing_provider/`) — concrete `IGameProvider` for iRacing. Its shared memory is self-describing rather than a fixed struct, so it is split into `irsdk_defines.h` (the SDK's raw layout), `irsdk_client.{h,cpp}` (variable table, rotating buffers, torn-read detection, mapped via `SharedMemRegion` in `utils/shmem_region.h`), `iracing_yaml.{h,cpp}` (a line scanner for the session info document) and `iracing_provider.{h,cpp}` (the mapping onto `NormalizedTelemetry`).

## Usage

```
telemetry_exporter [--port <COMn>] [--game acc|iracing] [--record <path.trec>] [--dump-vars]
```

`--port` names the COM port the dashboard is on (`--port COM5`); the session
`--port` names the COM port the dashboard is on (`--port COM5`); the session
prepends the `\\.\` device prefix so ports above COM9 resolve, and opens it at
115200 baud to match `fw/main/main.c`. Without it no `Serial` is constructed and
nothing is transmitted, and the CLI prints Speed/Lap/ABS every frame instead
(`PrintDebugView()` in `main.cpp`; the core never prints it).
A port that won't open at start fails `ExporterSession::Start()`. One that goes
away later (a failed or short write closes it) is `SerialState::kLost`:
`Tick()` calls `Serial::reopen()` about once a second, and `Send()` records
commands but doesn't send them meanwhile. Writes time out after 500 ms so a
stuck port can't freeze the tick.
nothing is transmitted, and the CLI prints Speed/Lap/ABS every frame instead
(`PrintDebugView()` in `main.cpp`; the core never prints it).
A port that won't open at start fails `ExporterSession::Start()`. One that goes
away later (a failed or short write closes it) is `SerialState::kLost`:
`Tick()` calls `Serial::reopen()` about once a second, and `Send()` records
commands but doesn't send them meanwhile. Writes time out after 500 ms so a
stuck port can't freeze the tick.
Without `--game`, whichever simulator is already running is autodetected.
`--dump-vars` prints iRacing's telemetry variable table and exits — the set of
variables depends on the car being driven, so this is how you find out what a
given car actually publishes.

### Console commands

While it runs, the exporter reads stdin (`console/console_commands.{h,cpp}`):
`skin <name>`, `reload`, `screen <n>`, `next`, `prev`, `backlight on|off|<0-100>`,
`overlay show|hide|toggle`, `reboot`, `help`. The COM port is exclusive, so this
is the only way to reach the dash while it streams. A reader thread parses lines
into a queue; the main loop drains it into `ExporterSession::Send()` before each
`Tick()`, which sends every command 3× with one seq (the dash dedupes), also
into the recording. The seq starts at a random value. Without `--port` or
`--record` commands are parsed and logged only. `ParseConsoleLine()` is pure and
built on the `Make…()` command builders the GUI will use too; both are tested in
`skin <name>`, `reload`, `screen <n>`, `next`, `prev`, `backlight on|off|<0-100>`,
`overlay show|hide|toggle`, `reboot`, `help`. The COM port is exclusive, so this
is the only way to reach the dash while it streams. A reader thread parses lines
into a queue; the main loop drains it into `ExporterSession::Send()` before each
`Tick()`, which sends every command 3× with one seq (the dash dedupes), also
into the recording. The seq starts at a random value. Without `--port` or
`--record` commands are parsed and logged only. `ParseConsoleLine()` is pure and
built on the `Make…()` command builders the GUI will use too; both are tested in
`tests/exporter/test_console_commands.cpp`.

### Screen bindings

`--key-next/--key-prev <key>` and `--button-next/--button-prev <n>` (plus
`--joystick <id>`) bind `CYCLE_SCREEN ±1` to a key or a wheel/joystick button.
`input/input_bindings.{h,cpp}` polls `GetAsyncKeyState()` and winmm's
`joyGetPosEx()` from `ExporterSession::Tick()`, so bindings work while the sim has
`joyGetPosEx()` from `ExporterSession::Tick()`, so bindings work while the sim has
focus; commands go out through the same send path as the console. The
platform-free half (`input/input_names.{h,cpp}`: key names ↔ VK codes via
`ParseKeyName()` / `KeyName()`, button numbers, `PressDetector`) is tested in
`tests/exporter/test_input_names.cpp`. The winmm reads themselves are in
`platform/devices.cpp`, shared with the GUI's button capture.
platform-free half (`input/input_names.{h,cpp}`: key names ↔ VK codes via
`ParseKeyName()` / `KeyName()`, button numbers, `PressDetector`) is tested in
`tests/exporter/test_input_names.cpp`. The winmm reads themselves are in
`platform/devices.cpp`, shared with the GUI's button capture.

### Adding a new game provider

`game_provider/README.md` is the full guide. In short:

1. Create a new directory (e.g., `rf2_provider/`) with its own `CMakeLists.txt`.
2. Implement `IGameProvider` — `Connect()` opens the shared memory handle, `Poll()` maps raw structs into `NormalizedTelemetry`.
3. Add `add_subdirectory(...)` in the exporter's `CMakeLists.txt` and link the new target to `session`.
4. Add a `GameChoice` value, map a `--game` value onto it in `main.cpp`, and handle it in `ExporterSession::SelectProvider()`.
3. Add `add_subdirectory(...)` in the exporter's `CMakeLists.txt` and link the new target to `session`.
4. Add a `GameChoice` value, map a `--game` value onto it in `main.cpp`, and handle it in `ExporterSession::SelectProvider()`.

## Testing

The exporter is Windows-only, but the parts of the iRacing provider that are just
arithmetic over a byte buffer run on the host: `tests/stubs/windows.h` stands in
for the Win32 mapping calls and `tests/exporter/` builds a synthetic irsdk region.
The same goes for the console parser, key names, the binding capture and the
settings file. Run them from the repo root with `make test` — no Windows, no
game, no hardware.

Everything in the exporter links static. `CMakeLists.txt` sets
`BUILD_SHARED_LIBS OFF` before fetching cJSON, whose own option would otherwise
turn every library into a DLL.
The same goes for the console parser, key names, the binding capture and the
settings file. Run them from the repo root with `make test` — no Windows, no
game, no hardware.

Everything in the exporter links static. `CMakeLists.txt` sets
`BUILD_SHARED_LIBS OFF` before fetching cJSON, whose own option would otherwise
turn every library into a DLL.
