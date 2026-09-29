# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project Overview

SimRacing dashboard monorepo: ESP32-S3 firmware for a physical sim racing display plus a desktop simulation that shares the same UI and telemetry code. The display renders real-time telemetry (RPM, speed, gear, fuel, etc.) received over serial using LVGL on an RGB LCD panel.

## Build Commands

### Desktop simulation (SDL2 + LVGL)
```bash
make config          # cmake -B build -DCMAKE_BUILD_TYPE=Debug -DBUILD_SIMULATION=ON
make build           # cmake --build build -j$(nproc)
make run             # builds then runs ./build/bin/simulation_main
make rebuild         # clean + config + build
make distclean       # rm -rf build
```

### ESP-IDF firmware (in fw/)
```bash
cd fw/
. $HOME/esp/esp-idf/export.sh   # once per shell
idf.py build
idf.py -p /dev/ttyUSB0 flash
idf.py monitor                  # serial monitor at 115200 baud
```

### Optional CMake flags
- `-DUSE_FREERTOS=ON` — enable FreeRTOS in the simulation (POSIX port)
- `-DENABLE_TESTING=ON` — enable test targets (testing infra is scaffolded but not yet populated)
- `-DASAN=ON` — enable AddressSanitizer in Debug builds

## Architecture

### Dual build system
The repo has two independent build systems:
1. **Root CMake** — standard CMake for the desktop simulation. Fetches LVGL v9.5 and optionally FreeRTOS via `FetchContent`. Sources shared components directly from `fw/components/`.
2. **ESP-IDF CMake** (`fw/CMakeLists.txt`) — uses `idf.py` / ESP-IDF's own CMake integration. Cannot be added as a subdirectory of the root build.

Shared components (`telemetry`, `common_ui_wrapper`, `render_engine`) have dual-mode CMakeLists that detect `ESP_PLATFORM` to work under both systems.

### Data flow (firmware)
```
UART (Core 0)  ──bytes──▸  telemetry_consumer  ──snapshot──▸  render_engine (Core 1)  ──▸  LVGL labels
```
- **telemetry_consumer** — byte-by-byte state-machine parser. Platform-abstracted: uses FreeRTOS semaphores on ESP32, pthreads on desktop.
- **render_engine** — binds telemetry fields to LVGL widgets via formatter functions and `offsetof`-based field selection. Only re-renders when the formatted text actually changes (cache comparison).
- **skin_engine** — loads dashboard layouts (`skin.json` plus fonts and images) at runtime from a *skins root*: `CONFIG_SKIN_ENGINE_ROOT` on the SD card (default `/sdcard/skins`), `simulation/assets` in the simulation. A skin is addressed by its directory name; `skin_catalog` validates names, resolves paths and picks the boot skin (`<root>/.active`, then `CONFIG_SKIN_ENGINE_DEFAULT_SKIN`, then the first skin found). Switching (`SET_SKIN <name>`, `RELOAD_SKIN`) is two-phase: `skin_engine_stage()` parses and validates with no LVGL, then `skin_engine_commit()` runs under the LVGL lock, unloads the old skin, loads the new one, rolls back on failure and shows a built-in error screen if the rollback fails too. A successful `SET_SKIN` is persisted to `.active`. Design: `docs/skin-switch/`.

### Telemetry protocol
Binary packet format over serial: `[0xAA 0x55] [TYPE] [LEN] [PAYLOAD] [CRC8]`. Packet types: powertrain (0x01), session (0x02), electronics (0x03), tyres (0x04), session_id (0x05), system command (0x10), heartbeat (0xFE). System commands (screen and skin switching, backlight, reboot) are queued by the consumer, deduped by (COMMAND, SEQ), and dispatched by the render loop; the exporter sends them from its stdin console. CRC-8/MAXIM over TYPE+LENGTH+PAYLOAD. Protocol structs in `fw/components/telemetry/telemetry_protocol.h` must stay in sync with the external Telemetry Exporter application.

### UI layer
`fw/common_ui/` is a git submodule (`emaforlin/simracing_dash_ui`) containing SquareLine Studio-generated LVGL code. The wrapper component in `fw/components/common_ui_wrapper/` provides the stable CMake integration so the submodule can be regenerated without breaking the build.

### Target hardware
ESP32-S3 with octal SPIRAM, 16MB flash, RGB LCD (1024x600), GT911 touch controller, I2C IO expander. Config in `fw/sdkconfig.defaults`.

## Coding Conventions

- C99 for C files, C++17 for simulation CMake (C++20 for ESP-IDF C++ files per project rules).
- `snake_case` for functions and variables (ESP-IDF convention).
- Every ESP-IDF API call must be checked via `ESP_ERROR_CHECK()` or explicit `esp_err_t` handling.
- Use `ESP_LOGx(TAG, ...)` for logging on ESP32 — never `printf`. Define a static `TAG` per file.
- Use `xTaskCreatePinnedToCore()` — always specify the target CPU core.
- Use `vTaskDelay(pdMS_TO_TICKS(ms))` — never busy-wait or `usleep` in firmware.
- Prefer static allocation; use `heap_caps_malloc()` for DMA/peripheral buffers. RAII in C++ where feasible.
- All source files must be registered in `idf_component_register` within their component's `CMakeLists.txt`.
