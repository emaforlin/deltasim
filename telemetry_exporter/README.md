# simracing_telemetry_exporter

This project is a telemetry exporter for simracing games, capable of reading telemetry data from multiple simulation games and exporting it to a serial port.

## Features

- Read telemetry data from multiple simracing games — Assetto Corsa Competizione
  and iRacing, both over shared memory
- Export telemetry data to a serial port
- Record a session to a `.trec` file for later replay (`tools/telemetry_replay`)

## Installation

```bash
git clone https://github.com/emaforlin/simracing_telemetry_exporter.git
cd simracing_telemetry_exporter
cmake -S . -B build
cmake --build build
```

## Usage

```bash
telemetry_exporter [--port <COMn>] [--game acc|iracing] [--record <path.trec>] [--dump-vars]
                   [--key-next <key>] [--key-prev <key>]
                   [--button-next <n>] [--button-prev <n>] [--joystick <id>]
```

- `--port` — COM port the dashboard is on, e.g. `--port COM5`. The `\\.\` device
  prefix is added for you, so ports above COM9 work by name. Omit it to run
  without a dashboard attached — only useful together with `--record` (it then
  prints speed, lap and ABS level as a quick check). The port is opened at
  115200 baud to match the firmware, and a port that won't open at start is a
  fatal error. If the port goes away later — the dash is unplugged, or a
  reboot takes the port with it — the exporter logs it, keeps running and
  reopens it about once a second; console commands typed meanwhile are
  recorded but not sent.
- `--game` — which simulator to read from. Omit it to autodetect whichever one is
  already running.
- `--record` — capture every packet built to a file, replayable with
  `tools/telemetry_replay`. See `docs/e2e-test-plan.md`.
- `--dump-vars` — print iRacing's telemetry variable table and exit. iRacing's
  variable set depends on the car, so this is how you check what a given car
  publishes.

The exporter can be started before the game: iRacing is picked up as soon as a
session loads, and leaving for the garage or pausing doesn't end the run.

### Console commands

While it runs, type a command and press Enter to send it to the dash:
`skin <name>`, `reload`, `screen <n>`, `next`, `prev`, `backlight on|off|<0-100>`,
`overlay show|hide|toggle`, `reboot`. `help` lists them. Each
command is sent three times with the same sequence number, which the dash uses
to apply it once; commands work even with no game running. Without `--port`
they are only parsed and logged (or recorded, with `--record`).

### Screen switching from a key or a wheel button

The next / previous dash screen can be bound to a keyboard key or to a button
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

### Settings file

The upcoming GUI (#56) saves its settings to
`%APPDATA%\SimRacingDash\exporter.json`: port, game, recording path, screen
bindings, recent skins, autostart and window placement. A field it can't use
falls back to its default and the rest of the file still loads. The
command-line exporter does not read this file; its flags are its only input.

## Code Conventions

To keep the codebase consistent and readable, please adhere to [Google C++ Code Conventions](https://google.github.io/styleguide/cppguide.html).