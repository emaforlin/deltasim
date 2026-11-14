# Implementing `IGameProvider`

`IGameProvider` (`game_provider.h`) is the abstraction that lets `telemetry_exporter`
support multiple simracing titles without the rest of the pipeline (`TelemetryPump`,
`TelemetryPacker`, `Serial`) knowing anything game-specific. If you're adding support for
a new game (iRacing, rFactor 2, Le Mans Ultimate, ...), this is the interface you implement.

```
Game (shared memory / UDP / file / ...)
  └─▶ YourProvider::Poll()  — reads raw game data, writes NormalizedTelemetry
        └─▶ TelemetryPump::Tick()  — poll → curate → pack → send
```

## The contract

```cpp
class IGameProvider {
 public:
  virtual ~IGameProvider() = default;

  virtual bool Connect() = 0;
  virtual bool Poll(NormalizedTelemetry& out) = 0;
  virtual const char* Name() const = 0;
};
```

### `Connect()`

Establishes whatever handle/socket/mapping is needed to read the game's telemetry.
Called once by `ExporterSession::Start()` (`app/session/exporter_session.cpp`) before the
poll loop begins.

- Return `true` only if the datasource is actually readable (e.g. `MapViewOfFile`
  succeeded, not just that `OpenFileMappingW` returned a non-null handle to a mapping
  that hasn't been sized yet — see the pitfalls below).
- Return `false` if the game isn't running / the datasource isn't available yet.
  A `false` return is **not fatal** — the session logs it and keeps running so the
  provider can connect later once the game starts. Do not throw or abort.
- Must be safe to call again later if you add reconnect support (idempotent: calling
  it twice shouldn't leak handles). None of the current callers retry `Connect()`
  automatically yet, but don't assume they never will.

### `Poll(NormalizedTelemetry& out)`

Called every tick (`TelemetryPump::Tick()`, driven by `ExporterSession::Tick()` at a
~16 ms / ~60 Hz cadence). Reads the latest snapshot from the game and writes it into
`out`, overwriting only the fields your game actually supports.

- Return `true` if a valid sample was written to `out`. `TelemetryPump::Tick()`
  short-circuits (packs and sends nothing this tick) when you return `false`, so a
  transient "no data yet" is cheap — just don't write partial garbage into `out` in
  that case.
- Return `false` if the datasource has gone away (game closed, shared memory
  unmapped, socket dropped, mapped pointer is null), or if there is simply nothing
  new this tick — the sim is paused, the driver is in the garage or the menus, or
  the frame counter hasn't advanced. This is the only signal `TelemetryPump`
  gets that there's no usable sample; there is no separate `IsConnected()` query,
  so don't swallow a disconnect and silently write stale data.
- A `false` return is **not** fatal and does not end the run. The session keeps
  polling and only logs a message once the gap has lasted about a second, so a
  provider is free to return `false` on individual frames without spamming the
  console or cutting a recording short. Quitting is the user's call (Ctrl-C).
- Reconnecting is the provider's business, not the session's. `IRacingProvider`
  retries its mapping from inside `Poll()` at a slow cadence, which is what lets
  the exporter be started before the game and survive the game being restarted.
  `ACCProvider` doesn't do this yet: it only opens its mappings in `Connect()`.
- `out` arrives holding whatever was written on the previous successful poll —
  it is **not** zeroed between calls (`TelemetryPump` keeps a single
  `NormalizedTelemetry m_telemetry` member and reuses it). If your game's raw struct
  doesn't carry a field this tick (e.g. it's optional/telemetry-off), decide explicitly
  whether to leave the stale value, clear it, or return `false` for the whole poll —
  don't rely on default-zero.
- Keep this fast and non-blocking. It runs on the main thread inline with packing and
  serial writes; a stall here throttles the whole 60 Hz loop.

### `Name() const`

Returns a short human-readable identifier ("ACC", "iRacing", ...) used only for
logging/console output (see `app/session/exporter_session.cpp`). No parsing is done on it — pick anything
readable.

## `NormalizedTelemetry` — the field contract

`common/normalized_telemetry.h` is the canonical in-process struct every provider must
populate. It's intentionally game-agnostic: translate your title's native units/enums
into these conventions rather than passing raw values through. The struct is grouped by
the protocol packet each block maps to (`PKT_SESSION_ID`, `PKT_SESSION`, `PKT_TYRES`,
`PKT_POWERTRAIN`, `PKT_ELECTRONICS`).

There are two kinds of reference implementation, and they're worth reading for different
reasons. `ACCProvider::Poll` (and `AC1Provider::Poll`, its twin for the original Assetto
Corsa) is the simple case: three fixed structs, dereference and assign. `IRacingProvider::Poll` is the awkward case: fields looked up by name in a
runtime table, a set of fields that changes with the car, and identity strings that have
to be scraped out of a YAML document.

Three enums accompany the struct — translate your title's native values into these rather
than passing raw ints through:

- `session_type_t` — `SESSION_UNKNOWN` (`-1`), `SESSION_PRACTICE`, `SESSION_QUALIFY`, `SESSION_RACE`, `SESSION_HOTLAP`.
- `tyre_position_t` — the per-corner array index order: `FL=0`, `FR=1`, `RL=2`, `RR=3`. Every `[4]` field below uses it.
- `tyre_compound_t` — `TYRE_UNKNOWN` (`-1`), `TYRE_SLICKS`, `TYRE_WET`, `TYRE_INTERMEDIATE`.

| Group (packet)                          | Field                                                                                     | Type              | Convention                                                                                                                                                                                 |
| --------------------------------------- | ----------------------------------------------------------------------------------------- | ----------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| Session Identity (`PKT_SESSION_ID`)     | `track_name` / `car_model`                                                                | `char[24]`        | null-terminated string, at most 23 bytes; ACC and AC1 convert their wide shared-memory strings with `CopyWideToNarrow` (`providers/common/wide_string.h`), which cuts a longer one at a character boundary                                                         |
|                                         | `session_type`                                                                            | `session_type_t`  | map your game's session enum onto the values above; `SESSION_UNKNOWN` for one with no equivalent                                                                                           |
| Session & Timing (`PKT_SESSION`)        | `delta_time_ms`                                                                           | `int`             | delta to reference lap, ms                                                                                                                                                                 |
|                                         | `current_lap_time_ms` / `best_lap_time_ms` / `last_lap_time_ms` / `predicted_lap_time_ms` | `int`             | milliseconds; `0` or negative when the game has no value. The packer sends any time <= 0 or over `TELEM_TIME_MAX_MS` (24 h) as `TELEM_TIME_NONE`                                           |
|                                         | `current_sector_time_ms` / `last_sector_time_ms`                                          | `int`             | milliseconds, same rule as the lap times                                                                                                                                                   |
|                                         | `current_lap` / `total_laps`                                                              | `int`             | completed laps / race lap count; `total_laps` is `TELEM_COUNT_NONE` (`0`) in a timed session or a game without one                                                                         |
|                                         | `position` / `total_cars`                                                                 | `int`             | 1-based race position, grid size                                                                                                                                                           |
| Tyres (`PKT_TYRES`)                     | `tyre_pressure[4]`                                                                        | `float`           | per-corner (`tyre_position_t` order), **psi** — convert if your game reports otherwise (`IRacingProvider` scales iRacing's kPa by `0.145038`) so one dashboard scale works for every title |
|                                         | `tyre_temp[4]`                                                                            | `float`           | per-corner core temperature, °C                                                                                                                                                            |
|                                         | `tyre_compound`                                                                           | `tyre_compound_t` | the fitted compound; `TYRE_UNKNOWN` if your game does not expose it                                                                                                                        |
| Powertrain (`PKT_POWERTRAIN`)           | `rpm`                                                                                     | `int`             | engine RPM                                                                                                                                                                                 |
|                                         | `gear`                                                                                    | `int`             | `-1`=R, `0`=N, `1..N`=forward gears (**not** the raw 0=R/1=N/2=1st scheme many sims use — see `ACCProvider::Poll`, which subtracts 1)                                                      |
|                                         | `speed`                                                                                   | `float`           | km/h                                                                                                                                                                                       |
|                                         | `throttle` / `brake` / `clutch`                                                           | `float`           | `0.0`–`1.0`                                                                                                                                                                                |
|                                         | `fuel_remaining`                                                                          | `float`           | liters (ACC's `fuel` is liters, although its documentation says kg)                                                                                                                        |
|                                         | `fuel_per_lap`                                                                            | `float`           | liters consumed per lap                                                                                                                                                                    |
|                                         | `fuel_used`                                                                               | `float`           | liters used since the last refuel or session change, `0.0` at the start of a stint: see `StintFuelTracker` (`providers/common/stint_fuel_tracker.h`)                                       |
|                                         | `laps_remaining_on_fuel`                                                                  | `float`           | estimated laps left on current fuel                                                                                                                                                        |
|                                         | `water_temp` / `oil_temp`                                                                 | `float`           | °C                                                                                                                                                                                         |
| Electronics & Setup (`PKT_ELECTRONICS`) | `ignition` / `starter_engaged` / `pit_limiter` / `headlights_on`                          | `bool`            | on/off — coerce from whatever truthy signal your game gives (ACC uses `!= 0`); `false` if your game does not have it                                                                       |
|                                         | `flashing_headlights`                                                                     | `bool`            | headlight flash active this instant; its own flag, independent of `headlights_on`                                                                                                          |
|                                         | `abs_working` / `tc_working`                                                              | `bool`            | _intervention active this instant_ — ACC coerces from `abs`/`tc > 0.0f`, distinct from the level settings below                                                                            |
|                                         | `abs_level` / `tc_level` / `tc_cut`                                                       | `int`             | driver-facing setting index (`0`=off or unavailable, `1..N`=level), not intervention strength                                                                                              |
|                                         | `engine_map`                                                                              | `int`             | driver-facing engine map index                                                                                                                                                             |
|                                         | `brake_temp[4]`                                                                           | `float`           | per-corner (`tyre_position_t` order), °C                                                                                                                                                   |

### No value

A field your game does not have, or has not set yet, carries a value its quantity can
never take, and the dash shows `--` or `-:--.---` instead of a number. The values are the
`TELEM_*_NONE` macros in `libs/protocol/telemetry_protocol.h`, which `NormalizedTelemetry`
includes. Write:

- `TELEM_FLOAT_NONE` (NaN) for a float reading: a temperature, a pressure, a fuel figure.
- `0`, or the game's own negative placeholder, for a time. The packer sends anything <= 0
  or over `TELEM_TIME_MAX_MS` as `TELEM_TIME_NONE`, so a game's "no lap yet" placeholder
  can pass through raw.
- `TELEM_COUNT_NONE` for `total_laps`.
- `SESSION_UNKNOWN` / `TYRE_UNKNOWN` for the enums. The packer sends them, and any value
  outside the enum, as `TELEM_ENUM_NONE`.
- `false` for a flag: a flag bit has no "no value", so document it as always 0 for your game.

### Fields a given game may not have

No sim publishes all of this, and the three providers differ in what they leave out:

| Field | ACC | AC1 | iRacing |
| --- | --- | --- | --- |
| `oil_temp` | `TELEM_FLOAT_NONE` (no such field) | `TELEM_FLOAT_NONE` (no such field) | real value |
| `water_temp` | real value | `TELEM_FLOAT_NONE` (no such field) | real value |
| `fuel_per_lap` / `laps_remaining_on_fuel` | real `fuelXLap` / `fuelEstimatedLaps` | `TELEM_FLOAT_NONE` (no such fields) | derived from the fuel used per lap |
| `ignition` | real value | explicit `false` (no such field) | on track and not stalled |
| `headlights_on` | `lightsStage != 0` | explicit `false` (no such field) | explicit `false` (no such variable) |
| `starter_engaged` | real value | explicit `false` (no such field) | explicit `false` (no such variable) |
| `tc_working` | real value | `tc > 0`, as ACC reads it (to be confirmed in game, #132) | explicit `false` (only the `dcTractionControl` _setting_ exists) |
| `brake_temp[4]` | real values | real values (`brakeTemp`) | `TELEM_FLOAT_NONE` (`LFbrakeLinePress` is pressure, not temperature) |
| `current_sector_time_ms` / `last_sector_time_ms` | real values | `0` (no running sector time) / real `lastSectorTime` | `TELEM_TIME_NONE` (no sector splits in the telemetry stream) |
| `delta_time_ms` | real `iDeltaLapTime`, signed by `isDeltaPositive` | `0` (no delta; the field has no "no value") | real `LapDeltaToSessionBestLap` |
| `total_laps` | `TELEM_COUNT_NONE` (`numberOfLaps` is not filled) | `numberOfLaps`, `TELEM_COUNT_NONE` when it is 0 (a timed session) | `SessionLaps` from the session YAML, `0` in a timed session |
| `total_cars` | static `numCars` (`activeCars` counts only the cars on track) | static `numCars` | entries in `Drivers`, minus the pace car |
| `session_type` | 0-3 one to one, hot stint superpole as `SESSION_QUALIFY`, any other `SESSION_UNKNOWN` | 0-3 one to one, time attack, drift and drag `SESSION_UNKNOWN` | parsed from the free-text `SessionType` |
| `tyre_compound` | from the `tyreCompound` name: `wet` → `TYRE_WET`, `dry` → `TYRE_SLICKS` | from the `tyreCompound` name: `inter` → `TYRE_INTERMEDIATE`, `wet` → `TYRE_WET`, any other → `TYRE_SLICKS` (a dry tyre), empty `TYRE_UNKNOWN` | `TYRE_UNKNOWN` (no verified source) |
| `abs_level` / `tc_level` / `engine_map` | always present | always `0` (no setting indexes in the blocks) | **car-dependent** — `0` when the car has no such control |
| `tc_cut` | always present (`TCCUT`) | always `0` | **car-dependent** — `dcTractionControl2`, `0` if absent |
| `flashing_headlights` | real value (`flashingLights`) | explicit `false` (no such field) | **car-dependent** — `dcHeadlightFlash`, `false` if absent |
| `predicted_lap_time_ms` | real `iEstimatedLapTime` | `0` (no estimate) | best lap + `LapDeltaToSessionBestLap`, `0` until both are valid |
| `fuel_used` | derived from `fuel` by `StintFuelTracker` (`usedFuel` is not read); `TELEM_FLOAT_NONE` in the menus | derived from `fuel` by `StintFuelTracker`, a new session being a new session type; `TELEM_FLOAT_NONE` in the menus | derived from `FuelLevel` by `StintFuelTracker`; `TELEM_FLOAT_NONE` without `FuelLevel` |

Write every field, including the ones your game doesn't have. `out` is not zeroed
between polls and `TelemetryPump`'s `NormalizedTelemetry` member is
default-initialised, so a field you never assign is shipped down the wire as
whatever happened to be in memory.

If your game exposes data with no equivalent field here, either leave it unmapped (talk
to whoever owns `telemetry_protocol.h` before extending the struct — it's shared with
firmware and the packer) or extend `NormalizedTelemetry` deliberately, updating this
table.

## Step-by-step: adding a new provider

Using `providers/acc/` as the reference implementation:

1. **Create a directory** next to `providers/acc/`, e.g. `telemetry_exporter/providers/rf2/`.

2. **Write the header.** Subclass `IGameProvider`, hold whatever connection state you
   need as private members (a shared-memory reader, a socket, a file handle, ...):

   ```cpp
   // rf2_provider.h
   #pragma once
   #include "providers/common/game_provider.h"

   class RF2Provider : public IGameProvider {
    public:
     RF2Provider();
     bool Connect();
     bool Poll(NormalizedTelemetry& out);
     const char* Name() const;

    private:
     // your connection/session state
   };
   ```

3. **Implement `.cpp`.** Map your game's native fields onto `NormalizedTelemetry` per
   the table above. Keep unit/index conversions inline and commented (see how
   `acc_provider.cpp` documents the gear-index shift) — the _why_ of a conversion is
   easy to lose otherwise.

4. **Add `CMakeLists.txt`**, mirroring `providers/acc/CMakeLists.txt`. A provider that
   includes `<windows.h>` defines its library in a function, so `tests/` can build a copy
   against `tests/stubs/windows.h`, and builds the real target only with the apps:

   ```cmake
   function(rf2_provider_add_library name)
       add_library(${name}
           "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/rf2_provider.h"
           "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/rf2_provider.cpp"
       )
       target_include_directories(${name} PUBLIC "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
       target_link_libraries(${name} PUBLIC game_provider)
       simracing_set_cxx20(${name})
   endfunction()

   if(EXPORTER_BUILD_APPS)
       rf2_provider_add_library(rf2_provider)
   endif()
   ```

   Linking `game_provider` is all you need: it pulls in `common` for
   `NormalizedTelemetry` and the `TELEM_*_NONE` values, and puts `EXPORTER_ROOT` on the
   include path, which is how you reach `SharedMemReader<T>` and `SharedMemRegion` —
   both header-only, so there is no second library to link.

5. **Register the subdirectory** in `telemetry_exporter/CMakeLists.txt`:

   ```cmake
   add_subdirectory(providers/rf2)
   ```

   Put it in the portable half of that file, next to `providers/acc` and
   `providers/iracing`: the function from step 4 already keeps the real target to
   Windows.

   and link the new target into the `session` library (`app/session/CMakeLists.txt`),
   which is what picks the provider for both the CLI and the GUI:

   ```cmake
   target_link_libraries(session
       ...
       PRIVATE
       game_provider
       telemetry_pump
       acc_provider
       rf2_provider   # add this
       ...
   )
   ```

6. **Wire it into the session**: add a `GameChoice` value (`common/exporter_config.h`),
   map a `--game` value onto it in `main.cpp`'s `ParseArgs()`, and handle it in
   `ExporterSession::SelectProvider()` (`app/session/exporter_session.cpp`) — plus, if the
   game can be detected cheaply, a probe in the autodetect chain there. Link the new
   target to `session` rather than to `telemetry_exporter`:

   ```cpp
   if (game == GameChoice::kRf2) {
     return std::make_unique<RF2Provider>();
   }
   ```

   The session holds the provider as a `std::unique_ptr<IGameProvider>`; nothing else
   downstream knows which game is running.

7. **Build and run** (`make build-exporter` from repo root, or `cmake --build --preset exporter`
   directly — see `telemetry_exporter/CLAUDE.md`) with the game running to verify
   `Connect()`/`Poll()` behave, then with the game closed to verify graceful `false`
   returns.

## Reading raw game memory safely

Two readers live in `providers/common/`; pick by whether your game's block has a size known at
compile time.

**Fixed-size blocks** (ACC and most titles): `SharedMemReader<T>`
(`providers/common/shmem_reader.h`) maps exactly `sizeof(T)`:

```cpp
SharedMemReader<SPageFilePhysics> physics_reader(ACC_PHYSICS);
// ...
if (!physics_reader.init()) { /* mapping not available yet */ }
auto* data = physics_reader.data();  // nullptr until init() succeeds
```

Notes specific to this helper:

- Mapping names are `std::wstring` (`OpenFileMappingW` requires `wchar_t*`) — define
  them as `L"..."` string literals near your raw struct definitions, the way
  `acc_shmem.h` does with `ACC_PHYSICS`/`ACC_GRAPHICS`/`ACC_STATIC`.
- `data()` returns the mapped pointer as-is with **no staleness or size check** —
  `init()` only confirms the mapping succeeded once. Always null-check the result of
  `data()` in `Poll()` before dereferencing (`ACCProvider::Poll` checks both readers
  before touching a single field).
- Raw structs read from shared memory must match the external game's memory layout
  exactly, including packing (`#pragma pack`) — see `acc_shmem.h`. Get this wrong and
  you'll read garbage or misaligned fields with no compiler warning.
- One `SharedMemReader<T>` per distinct shared-memory block (ACC exposes physics,
  graphics, and static blocks separately) — don't try to merge them into one struct.
- `init()` is idempotent, so `Connect()` can be safely retried or called twice
  (autodetection in `ExporterSession::SelectProvider()` probes a provider before adopting it).
- Two games can publish the same block names. Assetto Corsa and ACC both use
  `Local\acpmf_physics`, `_graphics` and `_static`, with different layouts, and nothing in
  the blocks says which game wrote them. The session tells them apart by the running
  process (`ClassifyKunosProcesses()` in `providers/common/kunos_game.h`, fed by
  `ListProcessNames()` in `app/platform/processes.h`), and does not connect a provider while
  the other game is the one running.
- A struct may stop at the last field the provider reads, as `ac1_shmem.h` does: the view is
  `sizeof(T)`, and one larger than the block the game created does not map. `static_assert`
  the offsets of what you read, so a field dropped or resized by mistake fails the build.

**Variable-size regions** (iRacing): `SharedMemRegion` (`providers/common/shmem_region.h`) maps the
whole section instead, because its real length is only discoverable by reading the header
at its start. `providers/iracing/irsdk_client.{h,cpp}` is the worked example, and it shows
the two problems that come with this shape of shared memory:

- **The field set isn't fixed.** iRacing publishes a variable table mapping names to
  offsets, and which variables exist depends on the car. Resolve names to indices once,
  when the table changes, and read by index in `Poll()` — and treat a missing variable as
  normal, not as an error.
- **The game writes while you read.** iRacing rotates several buffers and stamps each with
  a tick counter. Take the highest, copy it out, then re-check the counter; a change means
  the copy is torn. A counter that stops advancing is also the only reliable sign the game
  exited, since a mapped view outlives the process that created it and keeps reading as
  "connected" forever.

Both of these are testable on the host: `tests/stubs/windows.h` stands in for the Win32
mapping calls, and `tests/exporter/` builds a synthetic region to exercise the decoding
and the field mapping without Windows or the game (`make test`).

A fixed-struct provider is tested the same way: `tests/exporter/test_acc_provider.cpp`
registers one struct per block name in the stub's `winstub_named_mappings` and sets the
fields by name, never by offset, since `wchar_t` is 4 bytes on Linux and the layout is
not the game's there.

## Conventions checklist

- Follow the [Google C++ Style Guide](https://google.github.io/styleguide/cppguide.html)
  per `telemetry_exporter/CLAUDE.md` (`.clang-format` enforces `BasedOnStyle: Google`,
  4-space indent, 120-column limit).
- C++20.
- Class name in `PascalCase`, methods in `PascalCase` to match `IGameProvider`'s own
  method names (`Connect`, `Poll`, `Name` — not `snake_case`; that convention is for
  the ESP-IDF firmware side of the repo, not this Windows-only exporter).
- Keep provider-specific raw structs/enums (the `SPageFilePhysics`-equivalent for your
  game) in their own header inside your provider's directory, mirroring
  `providers/acc/acc_shmem.h` — don't leak them into `common/normalized_telemetry.h` or
  `providers/common/game_provider.h`.
- Don't add game-specific branching to `TelemetryPump`, `TelemetryPacker`, or
  `Serial` — if you need new behavior there, it belongs behind a `NormalizedTelemetry`
  field or a new provider-side conversion, not an `if (Name() == "iRacing")` check.

## Debugging without hardware

Run the CLI without `--port`: it then prints `Speed`/`Lap`/`ABS` to the console every
frame (`PrintDebugView()` in `main.cpp`) instead of writing to a COM port — a quick
way to sanity-check a new provider's `Poll()` mapping before wiring up serial output
or the physical dashboard at all. The GUI never prints it.
