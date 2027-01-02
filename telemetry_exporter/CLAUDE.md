# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this directory.

## Project Overview

A Windows-only C++20 application that reads telemetry data from simracing games via shared memory and transmits it over a serial port using a custom binary protocol. Part of the deltasim monorepo.

## Build

```bash
# From repo root (Windows; for the GUI, SDL2_DIR in the environment or -DSDL2_DIR=… once):
cmake --preset exporter
cmake --build --preset exporter    # build/exporter/bin/

# Or through the Makefile wrapper:
make config-exporter
make build-exporter

# Or this directory on its own:
cmake -S telemetry_exporter -B build/exporter-standalone
```

> The CLI and GUI use Windows shared memory and device APIs (`OpenFileMappingW`, `MapViewOfFile`, winmm, setupapi) and only build on Windows (`EXPORTER_BUILD_APPS`, on by default there). The portable libraries (`common`, `game_provider`, `recorder`, `telemetry_packer`, `console`, `input_names`, `config`, `log_buffer`, `dash_stream_reader`, `dash_info`, `dash_finder`, `firmware_xfer`, `updater`, `ipc`) configure on any host; the host tests link them. `iracing_provider` and `acc_provider` need `<windows.h>`, so `iracing_provider_add_library()` and `acc_provider_add_library()` let tests/ build a copy of each against its stub.

## Shared Protocol

`telemetry_protocol.h` lives in `libs/protocol/` and is shared with the firmware and simulation. The exporter links it as the `SimRacing::Protocol` CMake target — there is no local copy. Any protocol changes are a single commit. Its packet list: POWERTRAIN 0x01, SESSION 0x02, ELECTRONICS 0x03, TYRES 0x04, SESSION_ID 0x05, SYSTEM 0x10 (system commands, among them GET_INFO 0x07 and ENTER_UPDATE 0x08), XFER_BEGIN/DATA/END/ABORT 0x11-0x14 and HEARTBEAT 0xFE go to the dash; every type from 0x20 comes from it: DEVICE_INFO 0x20, XFER_ACK 0x21, XFER_RESULT 0x22. The version is `TELEM_PROTOCOL_MAJOR.MINOR` (1.1, the XFER transfer): appending a field to a payload or adding a packet type or command is a minor bump, anything else a major one. The exporter needs `libs/fw_update` too, for `xfer_sha256` only (`io/xfer/`), so the project enables C. `PackPacket()` and the firmware both frame with `telemetry_frame_build()`. The `.trec` recording format is there too, in `trec_format.h`: the recorder writes it, `tools/telemetry_replay` reads it.

## Code Conventions

- Follows [Google C++ Style Guide](https://google.github.io/styleguide/cppguide.html)
- `.clang-format` is configured with `BasedOnStyle: Google`, `IndentWidth: 4`, `ColumnLimit: 120`
- C++20 standard
- These rules are the exporter's own. The C code in `libs/` (the protocol headers it links) follows `docs/guides/esp-idf-rules.md`.

## Architecture

### Layout

The directories are grouped by their place in the data flow, not one per library
(#70). Each leaf directory is still its own CMake target, and the root
`CMakeLists.txt` adds the leaves one by one because every group straddles the
portable/Windows split.

```text
telemetry_exporter/
  main.cpp        the CLI, nothing but flag parsing
  common/         NormalizedTelemetry, ExporterConfig, LogSink — shared by every group
  providers/      one directory per game, reading its shared memory
    common/         IGameProvider + the two SharedMem* views
    acc/            ACCProvider            (Windows)
    iracing/        IRacingProvider
  pipeline/       TelemetryPump — poll → normalize → pack → send   (Windows)
  io/             everything a packet leaves through
    serial/         Serial (Windows), DashStreamReader
    recorder/       Recorder (.trec)
    packer/         TelemetryPacker
    xfer/           FirmwareSender + the image check: update-fw over XFER (#125)
  app/            the application around the pipeline
    session/        ExporterSession, SessionRunner   (Windows)
    config/         SavedConfig (the GUI's settings file)
    console/        the stdin command parser
    dash/           dash_info: DEVICE_INFO, the "dash: fw ..." status, update-fw's verdict;
                    dash_finder: which port the dash is on (port "auto", #229)
    input/          input_names (portable) + input_bindings (Windows)
    platform/       COM port / joystick enumeration, http_client_win  (Windows)
    update/         the firmware offer: manifest, policy, download checks, FirmwareUpdater (#128)
    ipc/            --ipc: JSON lines on stdin and stdout for the Companion app (#230)
  gui/            telemetry_exporter_gui, plus the portable log_buffer
```

Data flows through a pipeline of four layers:

```text
Game (shared memory)
  └─▶ IGameProvider::Poll()       — reads raw game structs, writes NormalizedTelemetry
        └─▶ TelemetryPump::Tick()  — poll → curate → pack → send
              ├─▶ TelemetryPacker      — curates NormalizedTelemetry into protocol structs,
              │                          frames them as binary packets (header + CRC-8/MAXIM)
              └─▶ Serial               — writes raw bytes to a COM port

Dash (UART0: ESP_LOG text + DEVICE_INFO frames)
  └─▶ Serial::read()                — non-blocking, once per ExporterSession::Tick()
        └─▶ DashStreamReader        — CRC-checked frames and log lines
              ├─▶ DashInfoTracker   — "dash: fw <v>, protocol <M>.<m>" / "dash: unknown (pre-1.0)"
              └─▶ LogSink (kDash)   — "dash: <line>"; the CLI prints it, the GUI drops it

update-fw <file> (console)
  └─▶ ExporterSession::UpdateFirmware()  — read + CheckFirmwareImage(); nothing sent if it fails
        └─▶ FirmwareSender::Tick()        — in place of the pump, once per session Tick()
              └─▶ XferLink (SerialXferLink) — ENTER_UPDATE, READY, 921600, BEGIN, DATA ⇄ ACK, END, RESULT
```

`main.cpp` is only the CLI: it maps flags onto an `ExporterConfig`
(`common/exporter_config.h`) and runs an `ExporterSession`. Keep behaviour out of
it, so the CLI and the GUI (#56) stay the same program.

### Key abstractions

- **`ExporterSession`** (`app/session/exporter_session.h`) — one run: picks the provider, opens the recorder and serial port, builds the screen bindings, and on each `Tick()` polls the bindings and runs `TelemetryPump::Tick()`. `Send()` is the one path every dash command takes (3× with one seq). `UpdateFirmware()` is the one that isn't: a transfer, during which `Tick()` drives a `FirmwareSender` instead of everything else. Not thread-safe. Status lines go through a `LogSink` (`common/log_sink.h`); the CLI's prints them.
- **`DashFinder`** (`app/dash/dash_finder.h`) — the search behind port `auto` (#229). Portable: the ports (`DashProbePorts`, at most one open) and the time are injected, one `Tick()` at a time. The session's ports are `SerialProbePorts` (`exporter_session.cpp`).
- **`FirmwareSender`** (`io/xfer/firmware_sender.h`) — the host side of the XFER bulk transfer (#125), the C++ twin of `tools/xfer_send.py`. Portable: it talks to an `XferLink` (write, read, set the baud) and reads time from an injected clock, one `Tick()` at a time. `progress()` is bytes acknowledged of the total; `result()` a `FirmwareUpdateResult` with a code and a one-line reason. `CheckFirmwareImage()` (`io/xfer/firmware_image.h`) runs first: `0xE9`, the ESP32-S3 chip id, `esp_app_desc_t` and the 4 MB slot, each with its own message; then `CheckFirmwareLayout()`: the image's partition layout must be the dash's, which `Start()` takes from DEVICE_INFO (#157). Protocol and timings: `docs/architecture/firmware-update.md`.
- **`FirmwareUpdater`** (`app/update/firmware_updater.h`) — the GUI's firmware offer (#128): once, reads GitHub's release list and then the `stable.json` of the highest published `fw-v*` release (`firmware_releases.h`, #227), downloads on request and verifies size, sha256, image version and the release signature (`firmware_signature.h`, #224: Mbed TLS, with `fw/release_key.pub.pem` compiled in), on a thread of its own. Portable: the `HttpClient` is injected, and WinHTTP's is in `app/platform/http_client_win.cpp`. `DecideFirmwareAction()` (`firmware_policy.h`) picks what the Dash panel says. Tested in `tests/exporter/test_firmware_policy.cpp`, `test_firmware_releases.cpp`, `test_firmware_manifest.cpp`, `test_firmware_download.cpp` and `test_firmware_signature.cpp`.
- **`SessionRunner`** (`app/session/session_runner.h`) — runs an `ExporterSession` on a worker thread every 16 ms, with a locked command queue and a `SessionStatus` snapshot, for the GUI and `--ipc`. `CancelFirmwareUpdate()` ends a running transfer on its next tick.
- **`SavedConfig`** (`app/config/config_file.h`) — the GUI's settings as JSON at `%APPDATA%\SimRacingDash\exporter.json`: an `ExporterConfig` plus recent skins, autostart and window placement. Loading never fails (bad fields fall back to defaults with a warning); saving is tmp + rename. The CLI does not read it; `--ipc` reads and writes it too, and changes part of it with `PatchConfig()` (`config_patch.h`, all or nothing). Platform-free except `DefaultConfigPath()`; tested in `tests/exporter/test_config_file.cpp`. Uses cJSON, fetched in `CMakeLists.txt` and built static.
- **`gui/`** — `telemetry_exporter_gui` (#56): Dear ImGui (FetchContent, v1.92) on SDL2's renderer, SDL2 static from vcpkg (`SDL2_DIR`), built only when `EXPORTER_BUILD_GUI` is ON and SDL2 is found. The exe is WIN32 subsystem and linked `-static`. `main_gui.cpp` owns the window, frame pacing (vsync focused, ~10 fps unfocused, ~4 fps minimised), DPI and the single-instance mutex. `GuiApp` (`gui_app.{h,cpp}`) draws everything and talks to the session only through `SessionRunner` (commands in, status out) and `LogBuffer` (log lines out). `LogBuffer` and `RateMeter` are platform-free and tested on the host. Draw no ImGui from the worker thread, and keep `<windows.h>` out of `gui_app.cpp` (the Save As dialog is in `file_dialog.cpp`).
- **`app/platform/devices.h`** — the Windows calls behind the GUI's pickers: `ListComPorts()` (SetupAPI, with Device Manager's names), `ListJoysticks()`, and `KeyCapture` / `ButtonCapture` ("press the key / button you want"). Their platform-free half is `app/input/capture_detector.h`, tested in `tests/exporter/test_capture_detector.cpp`.
- **`IGameProvider`** (`providers/common/game_provider.h`) — interface all game adapters implement: `Connect()`, `Poll(NormalizedTelemetry&)`, `Name()`, `Key()` (the `car_skins` prefix).
- **`NormalizedTelemetry`** (`common/normalized_telemetry.h`) — the canonical in-process telemetry struct shared between all layers.
- **`TelemetryPump`** (`pipeline/`) — the main loop driver; calls `Tick()` at ~60 Hz.
- **`TelemetryPacker`** (`io/packer/`) — stateless helpers that curate `NormalizedTelemetry` into protocol payloads, then frame them with a 4-byte header and CRC-8 trailer.
- **`ACCProvider`** (`providers/acc/`) — concrete `IGameProvider` for Assetto Corsa Competizione; three fixed structs read via `SharedMemReader<T>` (`providers/common/shmem_reader.h`).
- **`IRacingProvider`** (`providers/iracing/`) — concrete `IGameProvider` for iRacing. Its shared memory is self-describing rather than a fixed struct, so it is split into `irsdk_defines.h` (the SDK's raw layout), `irsdk_client.{h,cpp}` (variable table, rotating buffers, torn-read detection, mapped via `SharedMemRegion` in `providers/common/shmem_region.h`), `iracing_yaml.{h,cpp}` (a line scanner for the session info document) and `iracing_provider.{h,cpp}` (the mapping onto `NormalizedTelemetry`).

## Usage

```
telemetry_exporter [--port <COMn>|auto] [--game acc|iracing] [--record <path.trec>] [--dump-vars]
```

`--port` names the COM port the dashboard is on (`--port COM5`); the session
prepends the `\\.\` device prefix so ports above COM9 resolve, and opens it at
115200 baud to match `fw/main/main.c`, DTR and RTS cleared (RTS first) because the
board's auto-reset circuit wires RTS to EN and DTR to GPIO0: RTS asserted alone
holds the ESP32 in reset. Without it no `Serial` is constructed and
nothing is transmitted, and the CLI prints Speed/Lap/ABS every frame instead
(`PrintDebugView()` in `main.cpp`; the core never prints it).
A port that won't open at start fails `ExporterSession::Start()`. One that goes
away later (a failed or short write closes it) is `SerialState::kLost`:
`Tick()` calls `Serial::reopen()` about once a second, and `Send()` records
commands but doesn't send them meanwhile. Writes time out after 500 ms so a
stuck port can't freeze the tick.

`--port auto` (`kAutoPort`, also `"port": "auto"` in `exporter.json`) finds the
dash (#229). `DashFinder` goes over the COM ports present, one at a time: open
(through `Serial`), `GET_INFO` 3 times with one seq, and `kDashProbeWindow` (1 s)
for a `DEVICE_INFO`. The port that answers stays open and the session takes it
over; the port where the dash was last found is asked first. A port that won't
open or refuses the write is skipped at once, and Bluetooth serial ports are never
opened (opening one can block for seconds). Only `GET_INFO` is written to a port
before it answers, and the probes are not recorded. A round without an answer is
followed by the next `kDashProbeEvery` (1 s) later, for as long as the session
runs: `Start()` does not fail for lack of a dash, and a lost port starts a new
search in place of a reopen. Meanwhile the status is `SerialState::kSearching`,
`Send()` only records and `update-fw` is refused. Tested in
`tests/exporter/test_dash_finder.cpp`.

The port is read too (#122). Every open and reopen sends `GET_INFO` through
`Send()` (so it is recorded like any command) and the dash answers with
`DEVICE_INFO`. The session prints `dash: fw <version>, protocol <major>.<minor>`
once per change, or `dash: unknown (pre-1.0)` when nothing arrives within ~2 s
(`kDashInfoTimeoutTicks`); telemetry keeps flowing either way, and
`SessionStatus::dash` carries the same text to the GUI's status bar. The dash's
own ESP_LOG lines arrive on the same port: `DashStreamReader`
(`io/serial/dash_stream_reader.h`) splits them from the frames, and the session
logs each one as `LogLevel::kDash` prefixed `dash:`, which the CLI prints and
`LogBuffer` (the GUI's pane) drops. Nothing read from the dash is recorded.
`DashStreamReader` and `DashInfoTracker` (`app/dash/dash_info.h`) are tested in
`tests/exporter/test_dash_stream_reader.cpp` and `test_dash_info.cpp`.

Without `--game`, whichever simulator is already running is autodetected.
`--dump-vars` prints iRacing's telemetry variable table and exits — the set of
variables depends on the car being driven, so this is how you find out what a
given car actually publishes.

### Console commands

While it runs, the exporter reads stdin (`app/console/console_commands.{h,cpp}`):
`skin <name>`, `reload`, `page <n>`, `next`, `prev`, `backlight on|off|<0-100>`,
`overlay show|hide|toggle`, `reboot`, `update-fw <file>`, `help`. The COM port is
exclusive, so this is the only way to reach the dash while it streams. A reader
thread parses lines into a queue; the main loop drains it before each `Tick()`:
commands into `ExporterSession::Send()`, which sends each 3× with one seq (the
dash dedupes), also into the recording, and `update-fw` (`ConsoleLineKind::kUpdateFirmware`,
the rest of the line as `path`, one pair of quotes dropped) into
`ExporterSession::UpdateFirmware()`. The seq starts at a random value. Without `--port` or
`--record` commands are parsed and logged only. `ParseConsoleLine()` is pure and
built on the `Make…()` command builders the GUI will use too; both are tested in
`tests/exporter/test_console_commands.cpp`.

### Firmware update (update-fw)

`update-fw <file>` installs an image on the dash over the telemetry link (#125).
`ExporterSession::UpdateFirmware()` reads the file and runs `CheckFirmwareImage()`; a
refused file is logged and nothing is written. So is an image for another partition layout
than `DashInfoTracker::Info()`'s; with no DEVICE*INFO yet it sends GET_INFO and does not start. Then each `Tick()` runs only
`FirmwareSender::Tick()`: the pump, the recorder, the bindings and `PollDash()` pause,
and `Send()` refuses commands, so nothing lands between XFER frames and nothing of the
update is recorded. ENTER_UPDATE takes the session's next seq. The sender switches the
port to 921600 after READY (`Serial::setBaud()`, `SetCommState()` with RTS and DTR still
low) and back to 115200 when it ends, whatever the outcome; it relays the dash's log
lines as `kDash`. The session logs progress every 10 %. On a failure it logs the reason
and telemetry resumes; a pulled cable is `SerialState::kLost` as usual. On `OK` it
resets `CarSkinSwitcher`, then waits up to 30 s for the new image's self-test
(`InstallWatch` in `app/dash/dash_info.h`, portable, GET_INFO every 5 s): a DEVICE_INFO
with `PENDING_VERIFY` is not a verdict. It logs `update-fw: installed <version> on ota*<n>`or`update-fw: rolled back to <version>`. `FirmwareUpdateResult::may_be_installed`marks an
update that ended after END without a RESULT, where the session must not claim the dash
kept its firmware.`UpdateFirmwareImage()` is the same path for an image already in memory: the GUI's offer of the published firmware (`FirmwareUpdater`, #128) ends there.

### IPC mode (--ipc)

`telemetry_exporter --ipc` takes one JSON command per line on stdin and reports
everything as one JSON event per line on stdout, for the Companion app: a private
contract, described in [`docs/architecture/exporter-ipc.md`](../docs/architecture/exporter-ipc.md).
`app/ipc/` holds the messages (`ipc_protocol`) and what they do (`IpcServer`), both
portable; `ipc_main.cpp` is the Windows shell, built into the executable. Only
`IpcServer::Tick()` and its command handlers write: never print from the session's
thread. Tested in `tests/exporter/test_ipc_server.cpp` and `test_ipc_protocol.cpp`.

### Screen bindings

`--key-next/--key-prev <key>` and `--button-next/--button-prev <n>` (plus
`--joystick <id>`) bind `CYCLE_SCREEN ±1` to a key or a wheel/joystick button.
`app/input/input_bindings.{h,cpp}` polls `GetAsyncKeyState()` and winmm's
`joyGetPosEx()` from `ExporterSession::Tick()`, so bindings work while the sim has
focus; commands go out through the same send path as the console. The
platform-free half (`app/input/input_names.{h,cpp}`: key names ↔ VK codes via
`ParseKeyName()` / `KeyName()`, button numbers, `PressDetector`) is tested in
`tests/exporter/test_input_names.cpp`. The winmm reads themselves are in
`app/platform/devices.cpp`, shared with the GUI's button capture.

### Car → skin switching

`car_skins` in `exporter.json` (`ExporterConfig::car_skins`, `"<game>:<car id>"` → skin name) makes the session switch the dash skin from the car. The key's game part is `IGameProvider::Key()` (`"acc"`, `"ir"`), not the `game` field's `"iracing"`; the car id is `NormalizedTelemetry::car_id` (ACC `carModel`; iRacing `CarPath` of the `Drivers` entry of `PlayerCarIdx`), exporter-only and never on the wire. `CarSkinSwitcher` (`app/config/car_skin_map.{h,cpp}`) lower-cases keys, resolves unmapped cars to `"default"` (which the dash falls back on) and returns a `MakeSetSkin()` command for the first non-empty id and each change; an empty table switches nothing. `Tick()` only feeds it after a frame, and `Reset()`s it when a lost port reopens so the skin is sent again. `ExporterSession::Start()` builds it, `Tick()` feeds it and sends through `Send()`; edits apply at the next Start. Edit `exporter.json` with the GUI closed: `Save()` rewrites it. Tested in `tests/exporter/test_car_skin_map.cpp` and `test_config_file.cpp`.

### Adding a new game provider

`providers/README.md` is the full guide. In short:

1. Create a new directory under `providers/` (e.g., `providers/rf2/`) with its own `CMakeLists.txt`.
2. Implement `IGameProvider` — `Connect()` opens the shared memory handle, `Poll()` maps raw structs into `NormalizedTelemetry`.
3. Add `add_subdirectory(providers/rf2)` in the exporter's `CMakeLists.txt` — in the Windows-only half if it includes `<windows.h>` — and link the new target to `session`.
4. Add a `GameChoice` value, map a `--game` value onto it in `main.cpp`, and handle it in `ExporterSession::SelectProvider()`.

## Testing

The exporter is Windows-only, but the parts of the iRacing provider that are just
arithmetic over a byte buffer run on the host: `tests/stubs/windows.h` stands in
for the Win32 mapping calls and `tests/exporter/` builds a synthetic irsdk region.
The ACC provider runs there too: the stub hands each of its three block names the
struct `test_acc_provider.cpp` registered in `winstub_named_mappings`. The packer's
"no value" curation is tested in `test_telemetry_packer.cpp`.
The same goes for the console parser, key names, the binding capture and the
settings file. The firmware sender runs against the firmware's own code in
`test_firmware_sender.cpp`: an in-memory dash with `telemetry_consumer` and
`libs/fw_update` behind an `XferLink`, a baud on each side, and faults on request
(lost or corrupted ACKs, a lost chunk, a pulled cable). Run them from the repo root with `cmake --workflow --preset
host-tests` (or `make test`) — no Windows, no game, no hardware. The tests link
this directory's own targets, so a portable library must stay free of
`<windows.h>`, and a new source file in one reaches the tests without touching
`tests/CMakeLists.txt`.

Everything in the exporter links static. `cmake/Dependencies.cmake` sets
`BUILD_SHARED_LIBS OFF` before fetching cJSON, whose own option would otherwise
turn every library into a DLL.
