# Contributing

## Before you start

Open an issue first for anything bigger than a fix.

## Licence of contributions

A contribution is made under the licence of the files it changes: GPL-3.0-or-later with the
additional permission in [LICENSING.md](LICENSING.md) for the project's own code, MIT for
`libs/protocol/`, and the file's own licence for the third-party files in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). You keep the copyright of what you write, and
there is no CLA to sign.

## Host tests

You need git, CMake 3.25 or newer, Ninja and GCC.

```bash
cmake --workflow --preset host-tests
```

No SDL2, LVGL or board is needed.

## Simulation

The same tools plus SDL2; the [README](README.md#prerequisites) has the packages for each
system.

```bash
cmake --preset sim
cmake --build --preset sim
make sim
```

Its tests, with every host test:

```bash
cmake --workflow --preset sim-test
```

**The repository has no skins.** Until there is one in `simulation/skins/<name>/`, the
simulation opens on its error screen, and that is expected. To write one, see
[skin widgets](docs/architecture/skin-widgets.md).

## Firmware

You need ESP-IDF **v5.5.3**, the version `fw/dependencies.lock` pins; see its
[get started guide](https://docs.espressif.com/projects/esp-idf/en/v5.5.3/esp32s3/get-started/).

```bash
. $HOME/esp/esp-idf/export.sh
cd fw
idf.py build
```

No signing key is needed.

## Exporter

It builds on Windows with MinGW GCC and static SDL2: see
[its README](telemetry_exporter/README.md).

## Code style

- `fw/` and `libs/`: [the ESP-IDF coding rules](docs/guides/esp-idf-rules.md).
- The exporter: [telemetry_exporter/CLAUDE.md](telemetry_exporter/CLAUDE.md).

## Commits and pull requests

- Commit messages follow Conventional Commits, as the log shows (`fix(fw): ...`,
  `feat(exporter): ...`, `docs: ...`), with the issue's number.
- A pull request to `main` runs CI: host tests, simulation, firmware and exporter as the
  changed paths need.
- On a first contribution, CI waits for the maintainer's approval before it runs.
- A change that a host test can prove comes with one.

## Secrets

Never commit a key, a token or a password. If it happens, treat it as leaked and revoke it:
deleting it in a later commit is not enough.
