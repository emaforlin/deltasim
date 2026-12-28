# Repository profile: deltasim

Every ticket-analysis agent reads this first. It is the short form of `CLAUDE.md` and
`docs/guides/esp-idf-rules.md`; when those change in a way that matters for analysing a
ticket, change this file in the same commit. Where this file and `CLAUDE.md` disagree,
`CLAUDE.md` wins.

## Product

A physical sim-racing dashboard. ESP32-S3 firmware renders live telemetry (RPM, speed, gear,
fuel, tyres...) received over serial on a 1024x600 RGB LCD with LVGL. A desktop simulation
(SDL2) shares the same UI and telemetry code. A Windows telemetry exporter (C++20, CLI and
Dear ImGui GUI) reads the game and sends the packets. The people who use it: the driver in
the rig, the skin author, the exporter user.

## Layout and boundaries

| Path                     | What                                                                                                      | Built by                                     |
| ------------------------ | --------------------------------------------------------------------------------------------------------- | -------------------------------------------- |
| `fw/`                    | ESP-IDF app and board drivers only (`fw/components/`)                                                     | `idf.py`, gnu17                              |
| `libs/`                  | Portable C99 libraries: `protocol`, `esp_compat`, `telemetry`, `render_engine`, `skin_engine`, `dash_app` | Both: root CMake (gnu99) and ESP-IDF (gnu17) |
| `simulation/`            | SDL2 desktop app; skins under `simulation/assets/`                                                        | Root CMake                                   |
| `tests/`                 | Unity host tests, LVGL-free (`*_core` targets)                                                            | Root CMake, preset `host-tests`              |
| `telemetry_exporter/`    | Windows C++20 exporter; own `CLAUDE.md`                                                                   | Root CMake, preset `exporter`                |
| `tools/telemetry_replay` | Replays `.trec` recordings                                                                                | Root CMake                                   |
| `cmake/`                 | `Dependencies.cmake` (every FetchContent, pinned), `SharedLibraries.cmake`                                |                                              |

Rules that make a change expensive or wrong:

- `libs/` has no board dependency and calls ESP-IDF APIs only through `esp_compat`.
  `libs/` itself must not get a `CMakeLists.txt`.
- Code in `libs/` compiles as gnu99 on the desktop: a C11 feature that builds on the board
  can still break the simulation and the host tests.
- Each library has a dual-mode `CMakeLists.txt` (detects `IDF_PATH`). On the desktop it
  defines an LVGL-free core (`render_engine_core`, `skin_engine_core`) plus the full target
  when LVGL exists. `tests/` links the cores; it never lists component sources.
- Every source file is registered in its component's `idf_component_register`.
- `skin_engine` does not know the board's LVGL port: it gets `skin_engine_lock_ops_t`
  (firmware: `lvgl_port_lock`/`unlock`; simulation: `NULL`).

## Data flow (firmware)

```
uart_rx task (core 1) -> telemetry_consumer -> snapshot -> render task (core 0): render_engine -> LVGL task (core 1)
                                  \-> commands -> render task: dash_app -> skin_engine / board hooks
```

- `telemetry_consumer`: byte-by-byte state machine; FreeRTOS semaphores on the board,
  pthreads on the desktop.
- `render_engine`: binds telemetry fields to widgets with formatters and `offsetof`; redraws
  only when the formatted text changes.
- `skin_engine`: loads `skin.json` + fonts + images at runtime from a skins root (SD card on
  the board). Switching is two-phase: `skin_engine_stage()` (no LVGL) then
  `skin_engine_commit()` under the LVGL lock, with rollback. Design:
  `docs/architecture/skin-switch.md`.
- `dash_app`: system commands and the boot sequence for both platforms. A new opcode is one
  edit in `libs/dash_app/dash_app.c` plus its test in `tests/dash_app/`. Platform actions
  arrive as nullable `dash_app_hooks_t`.

## Contract surfaces (each has more than one side)

| Surface                                               | Defined in                                               | Other sides that must change in step                                                                                                   |
| ----------------------------------------------------- | -------------------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------- |
| Wire protocol `[0xAA 0x55][TYPE][LEN][PAYLOAD][CRC8]` | `libs/protocol/telemetry_protocol.h`                     | `libs/telemetry` consumer, `telemetry_exporter` sender and its tests                                                                   |
| System commands (0x10), deduped by (COMMAND, SEQ)     | `telemetry_protocol.h`, `libs/dash_app/dash_app.c`       | Exporter senders: `telemetry_exporter/app/console/`, `app/input/input_bindings.cpp`, `io/packer/`, `io/replay/command_resequencer.cpp` |
| `.trec` recording format                              | `libs/protocol/trec_format.h`                            | Exporter recorder, `tools/telemetry_replay`                                                                                            |
| `skin.json`                                           | `libs/skin_engine` parser                                | Every skin under `simulation/assets/` and on users' SD cards                                                                           |
| Kconfig options                                       | `libs/render_engine/Kconfig`, `libs/skin_engine/Kconfig` | `fw/sdkconfig.defaults`                                                                                                                |

Packet types in use: 0x01 powertrain, 0x02 session, 0x03 electronics, 0x04 tyres,
0x05 session_id, 0x10 system command, 0xFE heartbeat. CRC-8/MAXIM over TYPE+LEN+PAYLOAD.

## Hardware and coding rules (fw/ and libs/)

- ESP32-S3, octal PSRAM, 16 MB flash, RGB LCD streamed from PSRAM, GT911 touch, I2C IO
  expander. Configuration in `fw/sdkconfig.defaults`.
- Prefer static allocation; DMA buffers with `heap_caps_malloc()` and the right caps.
  A task-stack local over 512 bytes is `static` or allocated.
- Tasks with `xTaskCreatePinnedToCore()`, naming the core. No busy-waits.
- Every `esp_err_t` checked. `ESP_LOGx(TAG, ...)`, never `printf`.
- Configurable values are Kconfig options, not hard-coded macros.

## Verification available

- Host tests: `cmake --workflow --preset host-tests` (no SDL2, no LVGL; the clock is frozen
  by `ESP_COMPAT_FROZEN_CLOCK`).
- Simulation tests: preset `sim-test` (real LVGL, headless skin switch test).
- Firmware build in CI; anything about the panel, SD card, backlight or PSRAM timing can only
  be checked on hardware (HIL or a log line read off the device).

## Ticket conventions

- Functional specs live in GitHub issues, house format: Context / Proposal / To decide /
  Acceptance criteria / Related. `docs/` describes only what is true today.
- Title `<scope>: <lowercase imperative summary>`; labels only `enhancement`, `bug`,
  `documentation`.
- `issue-conformance` later audits a branch against the issue's acceptance criteria, from the
  code alone: every criterion must name something it can find in the repo.
- Estimates use the anchors in `.claude/skills/issue-writer/references/estimating.md`.
