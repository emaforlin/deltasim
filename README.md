# Deltasim

[![CI](https://github.com/emaforlin/deltasim/actions/workflows/ci.yaml/badge.svg?branch=main)](https://github.com/emaforlin/deltasim/actions/workflows/ci.yaml)

The firmware and tools of **Delta D0**, a sim-racing dashboard: a board with a 7-inch
1024x600 screen that shows live telemetry (gear, RPM, speed, lap times, fuel, tyres). A
Windows program reads it from Assetto Corsa Competizione or iRacing and sends it over USB.
What the screen shows is a _skin_, a folder on the SD card that you can change.

**It runs on one board:** the Waveshare **ESP32-S3-Touch-LCD-7B**, or the ESP32-S3-LCD-7B,
the same board without touch. The similar 800x480 boards, with no B in the name, do not
work. Read the [board guide](https://delta.e22labs.com/board) (in Spanish) before you buy one.

## Put it on your board

- **The first time, by cable, with a build of your own.** Install ESP-IDF v5.5.3, connect
  the board and run the commands below. This erases the board's flash; the SD card is not
  touched.

  ```bash
  cd fw/
  idf.py build
  idf.py -p /dev/ttyUSB0 erase-flash flash
  ```

- **After that, over the same cable, without boot mode.** The exporter's
  [`update-fw <file>`](telemetry_exporter/README.md#updating-the-dashs-firmware) or
  `tools/xfer_send.py --port /dev/ttyUSB0 <file>` installs a `fw.bin`: your own
  (`fw/build/fw.bin`) or an official release.
- **Official releases** are signed. None has been published yet: the
  [releases page](https://github.com/emaforlin/deltasim/releases) will list them. A dash
  on a release takes only the next release, until a cable flash puts your own build back.

The screen also needs a skin on the SD card, and this repository has none: without one the
dash shows an error screen. See [Skins on the SD card](#skins-on-the-sd-card).

More detail: [ESP-IDF Firmware](#esp-idf-firmware). To contribute, read
[CONTRIBUTING.md](CONTRIBUTING.md); to report a vulnerability, [SECURITY.md](SECURITY.md).
The terms of use are under [Licence](#licence).

## Project Structure

```text
libs/                   Portable C libraries, shared by the firmware, simulation, tests and exporter
  protocol/             telemetry_protocol.h, the wire format (header-only)
  esp_compat/           ESP-IDF shims for desktop builds (no-op on the target)
  telemetry/            Telemetry consumer: the byte-by-byte packet parser
  render_engine/        Binds telemetry fields to LVGL widgets
  skin_engine/          Loads dashboard layouts from JSON at runtime
  lv_conf/              lv_conf.h, the LVGL configuration
fw/                     ESP-IDF firmware for the ESP32-S3 hardware
  components/           Board drivers only (LCD, touch, SD, I2C, IO expander, LVGL port)
  main/                 app_main: boot, render loop, system commands
  preflight/            The preflight image: a separate, unsigned diagnostic project (see below)
simulation/             Desktop simulation (SDL2 + LVGL)
telemetry_exporter/     Windows app — reads game telemetry via shared memory, sends over serial
companion/              Delta Companion, the desktop app that drives the exporter (Tauri: Rust and React; its own build)
cmake/                  CMake modules (compiler warnings, dependencies, shared libs)
tests/                  Host unit tests (standalone build, no LVGL/SDL2 required)
```

## Quick Start

### Desktop builds: CMake presets

Every desktop build (the simulation, the host tests and the telemetry exporter) goes
through [`CMakePresets.json`](CMakePresets.json) at the repo root. The same
commands work from PowerShell, bash or zsh, from VS Code's CMake Tools, and in CI.
Each preset configures the root project with Ninja and GCC (MinGW on Windows)
into `build/<preset>/`.

| Preset          | Builds                                                                                                         | Needs                               |
| :-------------- | :------------------------------------------------------------------------------------------------------------- | :---------------------------------- |
| `sim`           | `simulation_main`                                                                                              | SDL2                                |
| `sim-test`      | `simulation_main`, its LVGL test `test_skin_switch`, and every host test                                       | SDL2                                |
| `sim-test-asan` | `sim-test` with AddressSanitizer                                                                               | SDL2, libasan (Linux)               |
| `host-tests`    | every test in `tests/`                                                                                         | a compiler, nothing else            |
| `exporter`      | `telemetry_exporter` and `telemetry_exporter_gui` on Windows; elsewhere only the exporter's portable libraries | static SDL2 from vcpkg, for the GUI |

```bash
cmake --preset sim                    # configure
cmake --build --preset sim            # build
ctest --preset sim-test               # run the tests (sim-test, sim-test-asan, host-tests)
cmake --workflow --preset host-tests  # configure, build and test in one go
```

Two settings come from outside the presets:

- `SDL2_DIR` points the `sim*` and `exporter` builds at an SDL2 install. On
  Windows that is vcpkg's static build,
  `<vcpkg>/installed/x64-mingw-static/share/sdl2`. Set it as an environment
  variable, or pass it once per build tree (`cmake --preset sim -DSDL2_DIR=…` or
  `make config SDL2_DIR=…`); CMake caches it. Without it, CMake searches the
  system (`libsdl2-dev` on Linux).
- `WARNINGS_AS_ERRORS=ON` adds `-Werror` to our own targets (not LVGL, cJSON,
  Unity or Mbed TLS).

Every dependency (LVGL, cJSON, Unity, Dear ImGui, Mbed TLS) is declared once, pinned to a
release tag, in [`cmake/Dependencies.cmake`](cmake/Dependencies.cmake). LVGL is
the same version the firmware locks in `fw/dependencies.lock`.

The `Makefile` is a thin wrapper over the presets (`make config`, `make build`,
`make test`, `make config-exporter`, …) and adds `make sim`, which runs the
simulation with arguments.

### Simulation (Linux / macOS)

#### Prerequisites

Install SDL2 and build tools:

- **Debian/Ubuntu:** `sudo apt install build-essential cmake ninja-build libsdl2-dev`
- **Arch:** `sudo pacman -S base-devel cmake ninja sdl2`
- **Fedora:** `sudo dnf install @development-tools cmake ninja-build SDL2-devel`
- **macOS:** `brew install sdl2 cmake ninja make`

#### Build & Run

```bash
cmake --preset sim           # or: make config
cmake --build --preset sim   # or: make build
make sim                     # run ./build/sim/bin/simulation_main
make sim SKIN=path/to/skin   # run with a custom skin
make sim SKINS_ROOT=path     # pick skins from another directory
make sim SERIAL=/dev/pts/3   # serial telemetry mode
```

`make config DEBUG_RENDER=1` (or `cmake --preset sim -DRENDER_ENGINE_DEBUG=ON`)
builds the render engine's binding instrumentation in.

Skins are the sub-directories of the skins root (`simulation/skins` by default).
The simulation boots the skin named in `<root>/.active`, then `test_skin`, then
the first skin found. A `SET_SKIN <name>` system command switches skins at
runtime and records the choice in `.active`. Press **F5** in the window to reload
the current skin from disk after you edit its `skin.json`.

### ESP-IDF Firmware

#### ESP-IDF Prerequisites

1. Install ESP-IDF following the [official guide](https://docs.espressif.com/projects/esp-idf/en/v5.5.3/esp32s3/get-started/) (v5.5.3)
2. Source the environment: `. $HOME/esp/esp-idf/export.sh`

The build needs no signing key, and a board running it takes any image over USB. A board on
an official release takes only the next official one, until a cable flash puts a build of
your own back ([firmware update](docs/architecture/firmware-update.md#signed-images-and-keys)).
An `fw/sdkconfig` from before this change keeps signing on: delete it and run
`idf.py fullclean`.

#### Build & Flash

The first flash onto partition layout 2 (#157) must be a full flash by cable, on an erased
chip: an update over the telemetry link cannot move a board to it, and `idf.py app-flash`
is not enough. An existing `fw/sdkconfig` keeps the old table offset and the build stops
with an error, so delete it first:

```bash
cd fw/
rm -f sdkconfig && idf.py fullclean
idf.py build
idf.py -p /dev/ttyUSB0 erase-flash flash
```

The erase matters: `nvs` and `nvs_keys` sit where older layouts had other data. Skins are
on the SD card and stay. After that, the usual build and flash:

```bash
cd fw/
idf.py build
idf.py -p /dev/ttyUSB0 flash
idf.py monitor                  # serial monitor at 115200 baud
```

Once a board runs this firmware, later images can go over the telemetry link instead,
into the inactive OTA slot, with no reset and no boot mode:

```bash
tools/xfer_send.py --port /dev/ttyUSB0 fw/build/fw.bin   # pyserial; 921600 baud by default
```

#### Preflight image

`fw/preflight/` is a small, separate ESP-IDF project (#166) that builds `preflight.bin`
with its own unsigned bootloader and partition table. Flashed onto a board, it shows
colour bars with a 4-digit code and prints one `PREFLIGHT ...` line on the serial port
saying whether the board is the supported one. It writes no eFuse, and its build refuses
every security option. It has its own build, apart from the product's
([details](docs/architecture/preflight-image.md)):

```bash
cd fw/preflight
idf.py build
idf.py flash monitor
```

#### Skins on the SD card

The dash loads its layout from the SD card. Put each skin in its own directory
under `/sdcard/skins` (a `skin.json` plus its fonts and images); the directory
name is the skin's name. Both the root and the default skin are set in
`idf.py menuconfig` → _Skin engine_ (`CONFIG_SKIN_ENGINE_ROOT`,
`CONFIG_SKIN_ENGINE_DEFAULT_SKIN`).

At boot the dash loads the skin named in `/sdcard/skins/.active`, then the
default skin, then the first skin it finds. A `SET_SKIN <name>` command switches
skins at runtime: the backlight goes off during the load, and a skin that fails
to load is rolled back to the previous one. A successful switch is written to
`.active`. If no skin can be loaded (no SD card, no skins, a broken skin with
nothing to roll back to), the dash shows an error screen with the reason, and a
later `SET_SKIN` can still recover.

### Telemetry Exporter (Windows)

The telemetry exporter reads game telemetry via Windows shared memory and sends it to the dashboard over a serial (COM) port.

```bash
cmake --preset exporter            # or: make config-exporter
cmake --build --preset exporter    # or: make build-exporter
```

The executables land in `build/exporter/bin/`.

It comes in two forms that share the same code:

- `telemetry_exporter`: a command-line program, described below.
- `telemetry_exporter_gui`: a window with the same features as buttons, plus
  device pickers and settings that are remembered between runs.

The GUI needs static SDL2 from vcpkg: set the `SDL2_DIR` environment variable
to `<vcpkg>/installed/x64-mingw-static/share/sdl2` (or pass
`make config-exporter SDL2_DIR=…`), then `make run-exporter-gui`.

While it streams, the command-line exporter reads commands for the dash from its console.
The COM port is exclusive on Windows, so this is how you reach the dash while
it runs:

| Command                      | Sends             | Effect on the dash                                             |
| :--------------------------- | :---------------- | :------------------------------------------------------------- |
| `skin <name>`                | `SET_SKIN`        | Switch to the skin in `<skins root>/<name>`                    |
| `reload`                     | `RELOAD_SKIN`     | Rebuild the active skin from the SD card                       |
| `page <n>`                   | `SET_SCREEN`      | Show page `n` of the active skin (0-based)                     |
| `next` / `prev`              | `CYCLE_SCREEN ±1` | Show the next / previous page                                  |
| `backlight on\|off\|<0-100>` | `SET_BACKLIGHT`   | Switch the backlight (no dimming yet: any level above 0 is on) |
| `overlay show\|hide\|toggle` | `DEBUG_OVERLAY`   | The render debug overlay (debug firmware builds only)          |
| `reboot`                     | `REBOOT`          | Restart the dash                                               |
| `help`                       | —                 | List the commands                                              |

The next / previous page can also be bound to a key or a wheel button, which
works while the sim has the focus: `--key-next F9 --key-prev F10` or
`--button-next 5 --button-prev 6`.

See [telemetry_exporter/README.md](telemetry_exporter/README.md) for the command-line options and the GUI, and [telemetry_exporter/providers/README.md](telemetry_exporter/providers/README.md) for adding a game provider.

### Host Unit Tests

```bash
cmake --workflow --preset host-tests   # or: make test (no SDL2/LVGL needed)
cmake --workflow --preset sim-test     # or: make test-all (adds test_skin_switch)
```

Tests live in `tests/`, one directory per component (`tests/skin_engine/`,
`tests/telemetry/`, `tests/exporter/`, ...), and are registered in
`tests/CMakeLists.txt`. They build without LVGL, SDL2 or Windows. Each one links
a target its component owns: the LVGL-free cores of the firmware components
(`skin_engine_core`, `render_engine_core`, `telemetry`) and the exporter's
portable libraries (`telemetry_packer`, `console`, `config`, …), so a source file
added to a component reaches its tests without touching `tests/`. The root
project adds `tests/` when `ENABLE_TESTING` is on, and `tests/` still configures on
its own (`cmake -S tests -B build/tests`).

## Continuous Integration

[`.github/workflows/ci.yaml`](.github/workflows/ci.yaml) runs on every pull
request to `main` and every push to `main`, and can be started by hand from the
Actions tab. _Host tests_ and _Firmware_ are required checks: a PR can only be
merged once both pass on a branch that is up to date with `main`.

On a pull request, a first _Changes_ job
([`.github/scripts/ci_filter.sh`](.github/scripts/ci_filter.sh)) reads the
paths the PR changes and runs only the jobs whose inputs they touch; the last
column below lists them. A change under `.github/workflows/` or
`.github/scripts/` runs every job, and so does any path no list names, or a
diff that fails. Docs, `.claude/`, the issue templates, `README.md`,
`CLAUDE.md`, `CONTRIBUTING.md`, `SECURITY.md`, `CODE_OF_CONDUCT.md`,
`THIRD_PARTY_NOTICES.md`, `LICENSE`, `LICENSING.md`, the `Makefile` and the
editor and format config files run none. A job skipped this way reports
_skipped_, which GitHub counts as passing, so the required checks still clear.
Pushes to `main` and manual runs always run every job.

| Job        | Runner                 | What it covers                                                                                                                                                                                                                                                                                                                 | Runs on a PR that changes                                                                                            |
| :--------- | :--------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------- |
| Host tests | `ubuntu-latest`        | Workflow preset `host-tests`: every test in `tests/`, including the exporter-to-firmware round trips (`test_telemetry_packer`, `test_console_commands`) that check both halves of `telemetry_protocol.h` against each other                                                                                                    | `CMakeLists.txt`, `CMakePresets.json`, `cmake/`, `libs/`, `tests/`, `tools/`, `telemetry_exporter/`, `fw/release_key.pub.pem`, `fw/preflight/` |
| Simulation | `ubuntu-latest`        | Workflow presets `sim-test` and `sim-test-asan`: builds `simulation_main`, runs `test_skin_switch` headless against real LVGL and the host tests, once plain and once with ASan                                                                                                                                                | The host tests' paths, plus `simulation/`                                                                            |
| Firmware   | `espressif/idf:v5.5.3` | `idf.py build` in `fw/`, and the preflight image in `fw/preflight/` (`fw/preflight/test/ci.sh`: its build, the security-option guard, no eFuse writer linked, QEMU), with the IDF version from `fw/dependencies.lock`. It builds the default profile, unsigned, then the release profile with a throwaway key. Uploads nothing | `fw/`, `libs/`                                                                                                       |
| Exporter   | `windows-latest`       | Builds the CLI and the GUI with MinGW GCC 15.2 and static SDL2 from vcpkg. Uploads both `.exe` files as the `exporter-<sha>` artifact                                                                                                                                                                 | `CMakeLists.txt`, `CMakePresets.json`, `cmake/`, `libs/`, `telemetry_exporter/`, `fw/release_key.pub.pem`             |
| Companion  | `windows-latest`       | The Delta Companion app: its view tests, its exporter client's tests (against a fake exporter and the one the _Exporter_ job just built), the licence list and the app. Uploads `delta-companion.exe` with that exporter as the `companion-<sha>` artifact | The exporter's paths, plus `companion/` |

The firmware job keeps IDF's ccache between runs (capped at 500 MB, restored
from the newest run, so a PR starts from `main`'s) and prints its hit rate
after the build.

Firmware versions for users are built, signed and published from the owner's
machine with `tools/release_fw.py`, not by CI: see
[docs/guides/publishing-firmware.md](docs/guides/publishing-firmware.md).

The exporter works the same way: the `exporter-<sha>` artifact holds
`telemetry_exporter.exe` and `telemetry_exporter_gui.exe`, both linked static,
so they run from the unpacked folder on a PC without MinGW.

Warnings don't fail the build yet: `WARNINGS_AS_ERRORS` at the top of the
workflow is `OFF` until the existing warnings are cleaned up. The firmware
already builds with IDF's `-Werror=all`.

## Telemetry Protocol

All three targets (firmware, simulation, exporter) share a single `telemetry_protocol.h` in [`libs/protocol/`](libs/protocol/telemetry_protocol.h). Protocol changes are a single commit — no cross-repo synchronization needed.

Binary packet format over serial: `[0xAA 0x55] [TYPE] [LEN] [PAYLOAD] [CRC8]`

| Packet Type | ID     | Description                                         |
| :---------- | :----- | :-------------------------------------------------- |
| Powertrain  | `0x01` | RPM, gear, speed, fuel, temps, pedals               |
| Session     | `0x02` | Lap times, sector times, delta, position            |
| Electronics | `0x03` | ABS, TC, engine map, brake temps, flags             |
| Tyres       | `0x04` | Tyre pressures, temperatures, compound              |
| Session ID  | `0x05` | Track name, car model, session type                 |
| System      | `0x10` | Command for the dash: page, skin, backlight, reboot |
| Heartbeat   | `0xFE` | Keep-alive, zero-length payload                     |

CRC-8/MAXIM over TYPE + LENGTH + PAYLOAD.

## Skin Format (`skin.json`)

The skin engine loads dashboard layouts from a JSON file at runtime. See below for the full schema.

### Root Level

```json
{
  "schema_version": 1,
  "name": "Skin Name",
  "resolution": [800, 480],
  "pages": [...]
}
```

| Property         | Type             | Description                                     |
| :--------------- | :--------------- | :---------------------------------------------- |
| `schema_version` | **Number**       | **Required**. Must be exactly `1`.              |
| `name`           | **String**       | Optional. Descriptive name (max 64 characters). |
| `resolution`     | **Number Array** | Optional. `[width, height]` in pixels.          |
| `pages`          | **Object Array** | **Required**. Page definitions (max 4).         |

### Pages

```json
{
  "name": "Main Page",
  "bg_color": "#FF000000",
  "widgets": [...]
}
```

| Property   | Type               | Description                                     |
| :--------- | :----------------- | :---------------------------------------------- |
| `name`     | **String**         | Optional. Internal name (max 64 characters).    |
| `bg_color` | **String (Color)** | Optional. Background color (see Colors).        |
| `widgets`  | **Object Array**   | Graphical elements to render (max 64 per page). |

### Widgets

All widgets share common geometry properties. Specific attributes depend on `type`.

#### Common Properties

| Property  | Type       | Description                                         |
| :-------- | :--------- | :-------------------------------------------------- |
| `type`    | **String** | **Required**. `"label"`, `"rect"`, or `"image"`.    |
| `x`       | **Number** | X position (default `0`).                           |
| `y`       | **Number** | Y position (default `0`).                           |
| `w`       | **Number** | Width in pixels (default `0`).                      |
| `h`       | **Number** | Height in pixels (default `0`).                     |
| `opacity` | **Number** | `0` (transparent) to `255` (opaque). Default `255`. |

#### Label (`"label"`)

| Property      | Type               | Description                                                                |
| :------------ | :----------------- | :------------------------------------------------------------------------- |
| `font`        | **String**         | Path to font `.bin` file.                                                  |
| `text_color`  | **String (Color)** | Text color.                                                                |
| `align`       | **String**         | `"left"` (default), `"center"`, or `"right"`.                              |
| `binding`     | **String**         | Telemetry data binding key (max 64 chars).                                 |
| `format`      | **String**         | `printf` format string, e.g. `%03d` (max 32 chars).                        |
| `static_text` | **String**         | Fallback text when binding is unavailable (default `"---"`, max 64 chars). |

#### Rectangle (`"rect"`)

| Property       | Type               | Description                           |
| :------------- | :----------------- | :------------------------------------ |
| `bg_color`     | **String (Color)** | Fill color.                           |
| `border_color` | **String (Color)** | Border color.                         |
| `border_width` | **Number**         | Border width in pixels (default `0`). |
| `radius`       | **Number**         | Corner radius (default `0`).          |

#### Image (`"image"`)

| Property | Type       | Description                               |
| :------- | :--------- | :---------------------------------------- |
| `src`    | **String** | Path to image `.bin` file (max 64 chars). |

### Color Format

Colors use RGBA hex strings: **`#RRGGBBAA`**

- `RR` / `GG` / `BB` — Red, Green, Blue channels
- `AA` — Alpha (`FF` = opaque, `00` = transparent)

Examples: `#000000FF` (opaque black), `#FF000080` (50% transparent red).

> Omitted properties use safe defaults (0, empty strings, etc.), except `schema_version` and `pages` which are required.

## Licence

The project's own code is under GPL-3.0-or-later ([LICENSE](LICENSE)), except `libs/protocol/`,
which is under MIT. [LICENSING.md](LICENSING.md) has the details: the permission for Espressif's
precompiled libraries, skins and names. Third-party code keeps its own licence, listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Additional Resources

- [ESP-IDF Documentation](https://docs.espressif.com/projects/esp-idf/)
- [LVGL Documentation](https://docs.lvgl.io/)
- [FreeRTOS Documentation](https://www.freertos.org/)
