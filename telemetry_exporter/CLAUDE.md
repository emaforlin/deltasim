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

### Key abstractions

- **`IGameProvider`** (`game_provider/game_provider.h`) — interface all game adapters implement: `Connect()`, `Poll(NormalizedTelemetry&)`, `Name()`.
- **`NormalizedTelemetry`** (`core/normalized_telemetry.h`) — the canonical in-process telemetry struct shared between all layers.
- **`TelemetryProvider`** (`telemetry_provider/`) — the main loop driver; calls `Tick()` at ~60 Hz.
- **`TelemetryPacker`** (`telemetry_packer/`) — stateless helpers that curate `NormalizedTelemetry` into protocol payloads, then frame them with a 4-byte header and CRC-8 trailer.
- **`ACCProvider`** (`acc_provider/`) — concrete `IGameProvider` for Assetto Corsa Competizione; reads shared memory via `SharedMemReader<T>` (`utils/shmem_reader.cpp`).

### Adding a new game provider

1. Create a new directory (e.g., `iracing_provider/`) with its own `CMakeLists.txt`.
2. Implement `IGameProvider` — `Connect()` opens the shared memory handle, `Poll()` maps raw structs into `NormalizedTelemetry`.
3. Add `add_subdirectory(...)` in the exporter's `CMakeLists.txt` and link the new target to `telemetry_exporter`.
