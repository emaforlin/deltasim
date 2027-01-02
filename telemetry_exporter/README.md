# simracing_telemetry_exporter

This project is a telemetry exporter for simracing games, capable of reading telemetry data from multiple simulation games and exporting it to a serial port.

## Features

- Read telemetry data from multiple simracing games — Assetto Corsa Competizione
  and iRacing, both over shared memory
- Export telemetry data to a serial port
- Record a session to a `.trec` file for later replay (`tools/telemetry_replay`)

## Installation

No build needed: every CI run of the Exporter job, which every push to `main` runs,
uploads an `exporter-<sha>` artifact with `telemetry_exporter.exe` and
`telemetry_exporter_gui.exe`. Download it from the run's Summary page (Actions tab),
unpack it anywhere on the sim PC and start either exe; both are linked static, so
nothing else has to be installed.

To build it yourself, from the root of the deltasim repo, on Windows with MinGW GCC and Ninja:

```bash
cmake --preset exporter            # or: make config-exporter
cmake --build --preset exporter    # or: make build-exporter
```

The executables land in `build/exporter/bin/`. This directory also configures
on its own (`cmake -S telemetry_exporter -B build/exporter-standalone`). Off
Windows only the portable libraries configure, the ones the host tests link
(`telemetry_packer`, `console`, `config`, `input_names`, `log_buffer`, …).

## Usage

```bash
telemetry_exporter [--port <COMn>|auto] [--game acc|iracing] [--record <path.trec>] [--dump-vars]
                   [--key-next <key>] [--key-prev <key>]
                   [--button-next <n>] [--button-prev <n>] [--joystick <id>]
```

- `--port` — COM port the dashboard is on, e.g. `--port COM5`. The `\\.\` device
  prefix is added for you, so ports above COM9 work by name. Omit it to run
  without a dashboard attached — only useful together with `--record` (it then
  prints speed, lap and ABS level as a quick check). The port is opened at
  115200 baud to match the firmware, with DTR and RTS held low: the board's
  auto-reset circuit wires RTS to the ESP32's EN, so RTS asserted keeps the
  dash in reset. A port that won't open at start is a fatal error. If the port goes away later — the dash is unplugged, or a
  reboot takes the port with it — the exporter logs it, keeps running and
  reopens it about once a second; console commands typed meanwhile are
  recorded but not sent.
- `--port auto` — the exporter finds the dash itself: it asks the serial ports
  one by one who they are, logs which one answered, and looks again if the dash
  is unplugged or moved to another USB socket. While the dash is missing, each of
  the PC's other serial devices is opened and sent a `GET_INFO` once per round
  (Bluetooth serial ports are left alone). A dash with firmware older than 1.0
  does not answer: choose its port by hand.
- `--game` — which simulator to read from. Omit it to autodetect whichever one is
  already running.
- `--record` — capture every packet built to a file, replayable with
  `tools/telemetry_replay`. See `docs/guides/e2e-test-plan.md`.
- `--dump-vars` — print iRacing's telemetry variable table and exit. iRacing's
  variable set depends on the car, so this is how you check what a given car
  publishes.

The exporter can be started before the game: iRacing is picked up as soon as a
session loads, and leaving for the garage or pausing doesn't end the run.

### Console commands

While it runs, type a command and press Enter to send it to the dash:
`skin <name>`, `reload`, `page <n>`, `next`, `prev`, `backlight on|off|<0-100>`,
`overlay show|hide|toggle`, `reboot`, `update-fw <file>`. `help` lists them. Each
command is sent three times with the same sequence number, which the dash uses
to apply it once; commands work even with no game running. Without `--port`
they are only parsed and logged (or recorded, with `--record`).

### Updating the dash's firmware

`update-fw <file>` installs a firmware image on the dash over the same cable,
without stopping the exporter:

```text
update-fw C:\Users\me\Downloads\fw.bin
```

- **The file** is the application image, `fw/build/fw.bin`. The path is
  the rest of the line, spaces included; quotes around it are dropped, so
  Explorer's "Copy as path" works.
- **Before anything is sent** it must be an ESP32-S3 application image that fits
  the dash's 4 MB slot, built for the dash's partition layout; otherwise the
  exporter says why and the dash is not touched. An image for another layout
  needs a cable flash (`idf.py flash`): an update cannot change the layout.
- **While it runs** telemetry and recording pause, the dash's screen goes dark,
  and other commands are refused. The image travels at 921600 baud, and the
  exporter prints the progress every 10 %.
- **When the dash has it**, the exporter prints `update-fw: the dash accepted
<version> and reboots into it`, goes back to 115200 and resumes telemetry.
- **It is installed once it passes its self-test**, about 10 s after the dash
  boots. The exporter waits for that, up to 30 s, and prints `update-fw:
installed <version> on ota_<n>`, or `update-fw: rolled back to <version>` if
  the new image did not boot or failed the test. Until then the dash refuses
  another update.
- **If it fails** (the dash refuses the image, the cable is pulled, the dash
  does not answer) the exporter prints the reason and resumes. The dash keeps
  the firmware it was running, unless the link was lost after the last byte: it
  may then install the image, and the exporter says so or shows its version
  when the dash is back. A pulled cable is reopened about once a second, like
  any lost port.
- **A dash on an official release takes only images signed with the same key**, so
  a build of your own goes on by cable (`idf.py flash`). A dash on a build of your
  own takes any image.
- **The dash needs firmware with update mode** (protocol 1.1, which the exporter
  prints as `dash: fw <version>, protocol 1.1`). A dash without update mode does
  not take it: flash it once with `idf.py flash`.

### Firmware updates from the GUI

Once per start the GUI checks which firmware is published. When it is newer than
the connected dash's, the top of the **Dash** panel says so. The command-line
exporter does not check.

What the line shows, with `<L>` the published version and `<D>` the dash's:

| When                                                                        | The line                                                                                                                         |
| --------------------------------------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------- |
| A newer version the dash can take                                           | `Firmware <L> is available; the dash runs <D>.` and **Update dash to <L>**                                                       |
| Nothing newer                                                               | `Firmware <D> is up to date.`                                                                                                    |
| The dash never said what it runs                                            | `Firmware <L> is available, but this dash does not say which firmware it runs: update it by cable.`                              |
| The dash runs a protocol the exporter cannot update (1.0, or another major) | `Firmware <L> is available, but this dash runs protocol <M>.<m>, which cannot be updated from the exporter: update it by cable.` |
| It is built for another partition layout                                    | `Firmware <L> is available, but it is built for partition layout <n> and this dash has layout <n>: update it by cable.`          |
| It speaks a newer protocol major than this exporter                         | `Firmware <L> needs a newer exporter: it speaks protocol <M>, this exporter <M>.<m>.`                                            |
| While updating                                                              | `Downloading firmware <L>...`, then `Updating dash: <pct>%`, then `Waiting for the dash's self-test...`                          |

Nothing is shown while stopped, with the port closed, before the dash has
answered, or when the check failed.

- **One click** downloads the image into memory, checks its size, its sha256 and
  its version against what is published, checks that it is signed with the
  release key built into the exporter, and then runs `update-fw` (above). A
  download that fails a check is dropped, the reason shows under the button, and
  nothing is sent to the dash.
- **The button is disabled while telemetry is live**: stop driving first. If
  telemetry starts again during the download, nothing is installed.
- **Update by cable** means `idf.py flash`, as in
  [Updating the dash's firmware](#updating-the-dashs-firmware).
- **What the check sends:** two GETs per start. First the repo's release list,
  `https://api.github.com/repos/emaforlin/deltasim/releases?per_page=100&page=1`
  (one more GET for each further 100 releases), then
  `<base>download/fw-v<version>/stable.json` for the highest `fw-v*` release.
  They carry User-Agent `DeltaSimExporter`, no cookies and nothing about you or
  the dash. The download is a GET of `<base>download/fw-v<version>/fw.bin`.
  GitHub answers the two files with a redirect to its file host, over HTTPS; the
  API's answer is not redirected. Drafts and pre-releases are never offered.
- **To turn it off**, close the GUI and set `"check_updates": false` in
  `exporter.json` (see [Settings file](#settings-file)). Nothing is requested
  then.
- **For a test server**, start the GUI with `--update-url <base>`, where `<base>`
  serves `releases.json`, `download/fw-v<version>/stable.json` and
  `download/fw-v<version>/fw.bin`. The smallest `releases.json` is
  `[{"tag_name": "fw-v1.4.0", "draft": false, "prerelease": false}]`. A fork's
  GitHub releases address (`https://github.com/<owner>/<repo>/releases/`) works
  too. `--update-url` does not override the opt-out, and the image still has to be
  signed with the release key. To test with a key of your own, build the exporter with
  `-DEXPORTER_RELEASE_KEY=<public key .pem>`.
- **Known limit:** the repo is private for now, and a private repo's release
  files need a login, so the offer only works against a test server until it is
  public (#212).

### Driving it from another program (--ipc)

`telemetry_exporter --ipc` is how the Companion app runs the exporter: it takes one
JSON command per line on stdin and answers with JSON lines on stdout. It starts
nothing until told to, and uses the GUI's [settings file](#settings-file), so close
the GUI first. The messages are in
[exporter-ipc.md](../docs/architecture/exporter-ipc.md).

### Page switching from a key or a wheel button

The next / previous dash page can be bound to a keyboard key or to a button
on the wheel, button box or any game controller Windows lists in `joy.cpl`:

```bash
telemetry_exporter --port COM3 --key-next F9 --key-prev F10
telemetry_exporter --port COM3 --button-next 5 --button-prev 6
```

- `--key-next`, `--key-prev` — `F1`–`F24`, `A`–`Z`, `0`–`9`, `NUMPAD0`–`NUMPAD9`,
  `PAGEUP`, `PAGEDOWN`, `UP`, `DOWN`, `LEFT`, `RIGHT`, `HOME`, `END`, `INSERT`,
  `DELETE`, `TAB`, `SPACE`, or a virtual-key code such as `0x70`.
- `--button-next`, `--button-prev` — button number 1–32, as `joy.cpl` shows it
  (Win+R → `joy.cpl` → Properties, then press the button to see its number).
- `--joystick` — which controller the buttons belong to, 0–15. Omit it to use
  the first one connected.

Both are read from the physical state every tick (~60 Hz), so they work while
the sim has the focus, and the sim still receives the key or button: pick one
the sim doesn't use, or one you want to do both. A held key or button switches
once. The wheel can be plugged in after the exporter starts; it is picked up
within about a second, and a disconnect is logged and retried. Only the first
32 buttons of a controller are visible to the exporter (winmm's limit).

## The GUI: telemetry_exporter_gui

The same exporter in a window, for when you'd rather click than type. It runs
without a console, and everything it does goes through the same session code
as the command line.

### Building it

The GUI needs SDL2, the static build from vcpkg's `x64-mingw-static` triplet
(the same one the desktop simulation uses). CMake finds it through the
`SDL2_DIR` environment variable:

```bash
SDL2_DIR="<vcpkg>/installed/x64-mingw-static/share/sdl2"   # PowerShell: $env:SDL2_DIR = "…"
cmake --preset exporter
cmake --build --preset exporter   # builds bin/telemetry_exporter.exe and bin/telemetry_exporter_gui.exe
make run-exporter-gui             # or start build/exporter/bin/telemetry_exporter_gui.exe
```

`cmake --preset exporter -DSDL2_DIR=…` (or `make config-exporter SDL2_DIR=…`)
passes it on the command line instead; CMake caches it, so once per build tree
is enough.

Without SDL2, CMake prints a warning and builds the command line alone
(`-DEXPORTER_BUILD_GUI=OFF` skips the GUI on purpose). Dear ImGui is fetched by
CMake. The exe is linked fully static, so it can be copied anywhere and started
from Explorer. Only one copy runs at a time: starting a second one brings the
first to the front.

### Using it

- **Connection:**
  - **Port** lists the serial ports present, by their Device Manager name.
  - **Game** is Auto-detect, ACC or iRacing.
  - **Record** saves every packet to a `.trec` file of your choice.
  - **Start / Stop** runs the session. The settings above it are locked while
    it streams.
  - **Start streaming when the app opens** does just that.
  - If Start fails, the reason shows under the button.
- **Status bar:**
  - the serial port: off, open, or lost and retrying;
  - the game, with frames per second, or "waiting" when the sim isn't
    publishing;
  - whether it is recording.
- **Dash:** one button for every command the console has. `update-fw` with a
  file of your own stays in the console; the published firmware is offered at
  the top of the panel
  ([Firmware updates from the GUI](#firmware-updates-from-the-gui)).
  - **< Prev** / **Next >**, and a page number with **Go**.
  - A skin name with **Apply**, the skins used before in its drop-down, and
    **Reload skin**.
  - Backlight on/off and the debug overlay.
  - **Reboot dash...**, which asks first.

  These buttons are enabled only while streaming.

- **Screen bindings:** **Change...** next to a key or button, then press the
  one you want. Esc cancels a key; a wheel button also picks the wheel it came
  from. Changes apply at once, even while streaming.
- **Telemetry:** gear, RPM, speed, fuel, lap and position as the exporter reads
  them, a quick check that data is flowing.
- **Log:** what the command line would have printed. **Copy** puts it on the
  clipboard.

### Switching skins by car

`exporter.json` can map cars to skins with a top-level `car_skins` object:

```json
"car_skins": { "acc:ferrari_488_gt3": "gt3_red", "ir:fia_f4": "f4" }
```

- **Key:** `<game>:<car id>`, compared without regard to case. The game is `acc` or `ir`
  (not `iracing`, which is the name of the `game` field). The car id is ACC's `carModel` or
  iRacing's `CarPath`.
- **Value:** the skin directory name on the dash's SD card.
- **Unmapped cars** get `SET_SKIN default`; the dash does not have a skin of that name and
  falls back to its boot default. While `car_skins` is empty nothing is switched.
- The switch is sent for the first car seen, each time the car changes, and again after
  a lost serial port comes back. Edits apply at
  the next Start.
- Edit the file with the GUI closed: it rewrites `exporter.json` on every change.

### Settings file

The GUI saves everything you set to `%APPDATA%\SimRacingDash\exporter.json`
as you change it:

- port, game and recording;
- screen bindings;
- the car → skin map (`car_skins`);
- recent skins;
- autostart;
- whether to check for firmware (`check_updates`);
- where the window was.

A field it can't use falls back to its default, and the rest of the file still
loads. The command-line exporter does not read this file; its flags are its
only input. [`--ipc`](#driving-it-from-another-program---ipc) reads and writes it
too.

`"port": "auto"` looks for the dash, as `--port auto` does. The GUI shows it as
"Automatic" but does not offer it in its list: write it in the file, with the GUI
closed.

Known limit: a recording path with characters outside your system's code page
(e.g. some accented or non-Latin folder names) can't be opened yet; the
recorder opens files with the narrow C API. The same goes for the file given to
`update-fw`.

## Layout

The directories follow the path a sample takes, from the game to the COM port:

```text
main.cpp        the CLI, nothing but flag parsing
common/         NormalizedTelemetry, ExporterConfig, LogSink — shared by every group
providers/      one directory per game  (common/ holds IGameProvider, then acc/, iracing/)
pipeline/       TelemetryPump — poll → normalize → pack → send
io/             serial/, recorder/, packer/, xfer/ — everything a packet leaves through
app/            session/, config/, console/, input/, platform/, update/
gui/            telemetry_exporter_gui, plus the portable log_buffer
```

Each leaf directory is its own CMake target. The portable ones build on any host and
are what the tests in `tests/exporter/` link; the rest need `<windows.h>` and are
listed separately in `CMakeLists.txt`.

To add support for another game, see [providers/README.md](providers/README.md).

## Code Conventions

To keep the codebase consistent and readable, please adhere to [Google C++ Code Conventions](https://google.github.io/styleguide/cppguide.html).
