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
```

- `--port` — COM port the dashboard is on, e.g. `--port COM5`. The `\\.\` device
  prefix is added for you, so ports above COM9 work by name. Omit it to run
  without a dashboard attached — only useful together with `--record`. The port
  is opened at 115200 baud to match the firmware, and a port that won't open is
  a fatal error.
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
`skin <name>`, `reload`, `screen <n>`, `next`, `prev`. `help` lists them. Each
command is sent three times with the same sequence number, which the dash uses
to apply it once; commands work even with no game running. Without `--port`
they are only parsed and logged (or recorded, with `--record`).

## Code Conventions

To keep the codebase consistent and readable, please adhere to [Google C++ Code Conventions](https://google.github.io/styleguide/cppguide.html).