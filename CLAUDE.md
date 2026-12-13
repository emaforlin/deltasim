# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project Overview

SimRacing dashboard monorepo: ESP32-S3 firmware for a physical sim racing display plus a desktop simulation that shares the same UI and telemetry code. The display renders real-time telemetry (RPM, speed, gear, fuel, etc.) received over serial using LVGL on an RGB LCD panel.

## Build Commands

### Desktop: CMake presets (primary)

`CMakePresets.json` at the root; Ninja + GCC (MinGW on Windows), build trees in `build/<preset>/`. Same commands from PowerShell and bash.

```bash
cmake --preset sim && cmake --build --preset sim   # simulation_main
cmake --workflow --preset host-tests               # tests/ only: no SDL2, no LVGL
cmake --workflow --preset sim-test                 # simulation + test_skin_switch + every host test
cmake --workflow --preset sim-test-asan            # same, with ASan (Linux)
cmake --preset exporter && cmake --build --preset exporter   # exporter CLI + GUI (Windows)
```

SDL2 for `sim*` and `exporter` (vcpkg `x64-mingw-static/share/sdl2` on Windows): `SDL2_DIR` environment variable, or `-DSDL2_DIR=…` / `make config SDL2_DIR=…` once per build tree (cached). `WARNINGS_AS_ERRORS=ON` in the environment for `-Werror`.

The Makefile is a thin wrapper over the presets:

```bash
make config / make build / make rebuild / make distclean   # preset sim
make sim SKIN=… SERIAL=…    # runs ./build/sim/bin/simulation_main
make test                   # preset host-tests
make test-all               # preset sim-test
make config-exporter / make build-exporter
```

### ESP-IDF firmware (in fw/)

```bash
cd fw/
. $HOME/esp/esp-idf/export.sh   # once per shell
espsecure.py generate_signing_key --version 2 --scheme rsa3072 keys/signing_key.pem   # once per machine; gitignored
idf.py build                    # signs fw.bin with keys/signing_key.pem, fails without it
idf.py -p /dev/ttyUSB0 flash
idf.py monitor                  # serial monitor at 115200 baud
../tools/xfer_send.py --port /dev/ttyUSB0 build/fw.bin   # update over XFER, no cable flash (pyserial)
```

### Optional CMake flags (the presets set the first three)

- `-DBUILD_SIMULATION=ON|OFF` — the simulation; ON fetches LVGL and needs SDL2
- `-DENABLE_TESTING=ON` — the root adds `tests/` (and the simulation's `test_skin_switch`)
- `-DBUILD_TELEMETRY_EXPORTER=ON` — the exporter; CLI and GUI on Windows, portable libraries elsewhere
- `-DASAN=ON` — enable AddressSanitizer in Debug builds
- `-DRENDER_ENGINE_DEBUG=ON` — render engine binding instrumentation

## Architecture

### Dual build system

The repo has two independent build systems:

1. **Root CMake** — standard CMake for every desktop build: the simulation, `tests/` and `telemetry_exporter/` (the latter two also configure on their own). Every `FetchContent` dependency (LVGL, cJSON, Unity, Dear ImGui) is declared once in `cmake/Dependencies.cmake`, pinned to a release tag; LVGL matches `fw/dependencies.lock`. Builds the portable libraries straight from `libs/` through `cmake/SharedLibraries.cmake`, which `tests/` includes too. The simulation's `lv_conf.h` is `simulation/lv_conf.h` (wraps `libs/lv_conf/lv_conf.h`).
2. **ESP-IDF CMake** (`fw/CMakeLists.txt`) — uses `idf.py` / ESP-IDF's own CMake integration. Cannot be added as a subdirectory of the root build. Picks up `libs/` through `EXTRA_COMPONENT_DIRS` and `libs/lv_conf/` as an include directory. `fw/components/` holds the board drivers only.

`libs/` holds the portable libraries: no board dependency, and ESP-IDF APIs only through `esp_compat`. `libs/` itself must not get a `CMakeLists.txt`: ESP-IDF would then treat the whole directory as one component.

- `protocol` — header-only (`SimRacing::Protocol`): `telemetry_protocol.h`, the wire packets, linked by `telemetry` and the exporter; `trec_format.h`, the `.trec` recording format, written by the exporter's recorder and read by `tools/telemetry_replay`.
- `esp_compat` — the single `esp_compat.h`: ESP-IDF error, log, heap and timer shims for desktop builds, empty under `ESP_PLATFORM`. `ESP_COMPAT_FROZEN_CLOCK` freezes `esp_timer_get_time()` at 0; `tests/` defines it.
- `telemetry`, `render_engine`, `skin_engine`, `dash_app` — see the data flow below. `skin_engine` does not know the board's LVGL port: `skin_engine_init()` takes a `skin_engine_lock_ops_t` (the firmware passes `lvgl_port_lock`/`lvgl_port_unlock`, the simulation `NULL`).
- `fw_update` — LVGL-free (`fw_update_core` on the desktop): the receiving end of the XFER bulk transfer, a state machine over injected sinks (`fw_update_flash_ops_t`), plus a software SHA-256. `fw/main/update_mode.c` provides the `esp_ota_*` sink and the update task (rendering parked, UART0 at the transfer's baud with an 8 KB RX buffer through `host_link_reconfigure()`), `tests/fw_update/` a RAM fake, `tools/xfer_send.py` the bench sender. Design: `docs/architecture/firmware-update.md`.
- `license` — LVGL-free (`license_core` on the desktop): checks a 108-byte device certificate (#146) against compiled-in public keys and the chip's factory MAC, the signature through an injected verifier (`license_mbedtls_verify`, mbedTLS on both builds). `fw/main/license_port.c` reads the MAC with `esp_efuse_mac_get_default()`; `-DFW_LICENSE_SELFTEST=ON` builds a bench image that runs the golden vectors at boot. Design: `docs/architecture/device-certificate.md`.

These libraries have dual-mode CMakeLists that detect `IDF_PATH` to work under both systems. On the desktop each defines an LVGL-free core target (`render_engine_core`, `skin_engine_core`), plus the full target when an `lvgl` target exists. `tests/` links the cores and the exporter's portable libraries; it never lists component sources. Its stub builds (`render_engine` per debug configuration, `dash_app` against fake engines, `iracing_provider` and `acc_provider` against a fake `windows.h`) come from `render_engine_add_library()`, `dash_app_add_library()`, `iracing_provider_add_library()` and `acc_provider_add_library()`, which the libraries define.

### Data flow (firmware)

```
uart_rx task (Core 1)  ──bytes──▸  telemetry_consumer  ──snapshot──▸  render task (Core 0): render_engine  ──▸  LVGL task (Core 1)
                                           └──commands──▸  render task: dash_app  ──▸  skin_engine / board hooks
```

- **telemetry_consumer** — byte-by-byte state-machine parser. Platform-abstracted: uses FreeRTOS semaphores on ESP32, pthreads on desktop.
- **render_engine** — binds telemetry fields to LVGL widgets via formatter functions and `offsetof`-based field selection. Only re-renders when the formatted text actually changes (cache comparison), plus `render_engine_tick()`, which both render loops call after the poll to re-apply blinking `led_strip`s between packets.
- **skin_engine** — loads dashboard layouts (`skin.json` plus fonts and images) at runtime from a _skins root_: `CONFIG_SKIN_ENGINE_ROOT` on the SD card (default `/sdcard/skins`), `simulation/skins` in the simulation (`make sim` passes it as `--skins-root`; the binary alone defaults to `./skins`). A skin is addressed by its directory name; `skin_catalog` validates names, resolves paths and picks the boot skin (`<root>/.active`, then `CONFIG_SKIN_ENGINE_DEFAULT_SKIN`, then the first skin found). Switching (`SET_SKIN <name>`, `RELOAD_SKIN`) is two-phase: `skin_engine_stage()` parses and validates with no LVGL, then `skin_engine_commit()` runs under the LVGL lock, unloads the old skin, loads the new one, rolls back on failure and shows a built-in error screen if the rollback fails too. A successful `SET_SKIN` is persisted to `.active`. Design: `docs/architecture/skin-switch.md`.
- **dash_app** — executes system commands and the boot sequence, once for both platforms. Boot is two phases: `dash_app_boot_prepare()` picks the skin and loads its assets with no LVGL, and `dash_app_boot_finish()` builds the UI or shows the error screen, under the LVGL lock. The firmware keeps the LCD and LVGL bring-up between them, so the SD reads stay before the panel streams from PSRAM; the simulation calls them back to back. `dash_app_dispatch()` checks arguments, wraps screens, and runs the whole skin switch (stage → is-current → commit → refresh → persist `.active`). The render loop calls it under the LVGL lock. Platform actions come in as nullable `dash_app_hooks_t`: the firmware blanks the backlight around a commit and sets its resync flag, drives `SET_BACKLIGHT` and `REBOOT`; the simulation passes no hooks. A new opcode is one edit, in `libs/dash_app/dash_app.c`, with its test in `tests/dash_app/`.

### Telemetry protocol

Binary packet format over serial, the same in both directions: `[0xAA 0x55] [TYPE] [LEN] [PAYLOAD] [CRC8]`, built by `telemetry_frame_build()`. Host → dash types: powertrain (0x01), session (0x02), electronics (0x03), tyres (0x04), session_id (0x05), system command (0x10), XFER_BEGIN (0x11), XFER_DATA (0x12), XFER_END (0x13), XFER_ABORT (0x14), heartbeat (0xFE). Every type at or above 0x20 goes dash → host: DEVICE_INFO (0x20), sent at boot and on `SYS_CMD_GET_INFO` (0x07), with the protocol version, the skin schema, the OTA slot and rollback flags, the firmware version, the licence state and the factory MAC; XFER_ACK (0x21), XFER_RESULT (0x22) and DEVICE_CERT (0x23), the stored device certificate, sent on `SYS_CMD_GET_CERT` (0x09). The XFER packets are the bulk transfer: after `SYS_CMD_ENTER_UPDATE` (0x08) they carry a signed firmware image into the inactive OTA slot, in 4 KB blocks with an ACK per block, through `libs/fw_update`. Design: `docs/architecture/firmware-update.md`. The protocol is versioned `TELEM_PROTOCOL_MAJOR.MINOR` (1.2): a field appended to a payload or a new packet type or command is a minor bump, anything else a major one (1.1 is the XFER transfer: a dash at 1.1 can be updated over the link); a dash that never answers GET_INFO is "pre-1.0". The firmware sends frames and ESP_LOG text on the same UART0 through one mutex (`fw/main/host_link.c`), so a log line never splits a frame; the exporter splits them apart with `DashStreamReader`. System commands (page and skin switching, backlight, reboot, GET_INFO, ENTER_UPDATE, GET_CERT) are queued by the consumer, deduped by (COMMAND, SEQ), and dispatched by the render loop through `dash_app`; the exporter sends them from its stdin console, and GET_INFO on every port open. The exporter's `update-fw <file>` sends a firmware image over XFER (`FirmwareSender` in `telemetry_exporter/io/xfer/`), the same sequence as `tools/xfer_send.py`. CRC-8/MAXIM over TYPE+LENGTH+PAYLOAD. A field the game does not have carries its "no value" sentinel (`TELEM_*_NONE` in `telemetry_protocol.h`), which the exporter's packer applies and the formatters show as `--` or `-:--.---`. Protocol structs in `libs/protocol/telemetry_protocol.h` must stay in sync with the external Telemetry Exporter application.

### Target hardware

ESP32-S3 with octal SPIRAM, 16MB flash, RGB LCD (1024x600), GT911 touch controller, I2C IO expander. Config in `fw/sdkconfig.defaults`.

Flash layout 2 in fw/partitions.csv, with the table itself at 0x10000 (`CONFIG_PARTITION_TABLE_OFFSET`, 64 KB for the bootloader): nvs, otadata, phy_init, nvs_keys, two 4 MB OTA slots (ota_0, ota_1) and a 64 KB coredump partition; 0x830000-16 MB is unallocated. An update cannot change the layout, and an image boots only on the one it was built for: `fw.bin` carries its layout in a `telemetry_image_desc_t`, DEVICE_INFO reports the dash's, and both senders refuse a mismatch (`docs/architecture/firmware-update.md`, "Partition layout"). Bootloader rollback is on: a PENDING_VERIFY image validates itself 10 s after boot (fw/main/main.c).

## Documentation

`docs/` holds only how the system works today (`docs/README.md` is the index). Functional and technical specs for a change go in its GitHub issue, not in `docs/`; once it lands, what stays true moves into `docs/architecture/`.

## Coding Conventions

The ESP-IDF and C rules for `fw/` and `libs/` live in `docs/guides/esp-idf-rules.md`, imported here:

@docs/guides/esp-idf-rules.md
