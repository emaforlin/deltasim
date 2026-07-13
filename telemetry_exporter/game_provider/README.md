# Implementing `IGameProvider`

`IGameProvider` (`game_provider.h`) is the abstraction that lets `telemetry_exporter`
support multiple simracing titles without the rest of the pipeline (`TelemetryProvider`,
`TelemetryPacker`, `Serial`) knowing anything game-specific. If you're adding support for
a new game (iRacing, rFactor 2, Le Mans Ultimate, ...), this is the interface you implement.

```
Game (shared memory / UDP / file / ...)
  └─▶ YourProvider::Poll()  — reads raw game data, writes NormalizedTelemetry
        └─▶ TelemetryProvider::Tick()  — poll → curate → pack → send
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
Called once at startup by `main.cpp` before the poll loop begins.

- Return `true` only if the datasource is actually readable (e.g. `MapViewOfFile`
  succeeded, not just that `OpenFileMappingW` returned a non-null handle to a mapping
  that hasn't been sized yet — see the pitfalls below).
- Return `false` if the game isn't running / the datasource isn't available yet.
  A `false` return is **not fatal** — `main.cpp` logs it and keeps running so the
  provider can connect later once the game starts. Do not throw or abort.
- Must be safe to call again later if you add reconnect support (idempotent: calling
  it twice shouldn't leak handles). None of the current callers retry `Connect()`
  automatically yet, but don't assume they never will.

### `Poll(NormalizedTelemetry& out)`

Called every tick (`TelemetryProvider::Tick()`, driven from `main.cpp`'s loop at a
~16 ms / ~60 Hz cadence). Reads the latest snapshot from the game and writes it into
`out`, overwriting only the fields your game actually supports.

- Return `true` if a valid sample was written to `out`. `TelemetryProvider::Tick()`
  short-circuits (packs and sends nothing this tick) when you return `false`, so a
  transient "no data yet" is cheap — just don't write partial garbage into `out` in
  that case.
- Return `false` if the datasource has gone away (game closed, shared memory
  unmapped, socket dropped, mapped pointer is null). This is the only signal
  `TelemetryProvider`/`main.cpp` gets that the game disconnected — there is currently no
  separate `IsConnected()` query, so don't swallow a disconnect and silently write
  stale data.
- `out` arrives holding whatever was written on the previous successful poll —
  it is **not** zeroed between calls (`TelemetryProvider` keeps a single
  `NormalizedTelemetry m_telemetry` member and reuses it). If your game's raw struct
  doesn't carry a field this tick (e.g. it's optional/telemetry-off), decide explicitly
  whether to leave the stale value, clear it, or return `false` for the whole poll —
  don't rely on default-zero.
- Keep this fast and non-blocking. It runs on the main thread inline with packing and
  serial writes; a stall here throttles the whole 60 Hz loop.

### `Name() const`

Returns a short human-readable identifier ("ACC", "iRacing", ...) used only for
logging/console output (see `main.cpp`). No parsing is done on it — pick anything
readable.

## `NormalizedTelemetry` — the field contract

`core/normalized_telemetry.h` is the canonical in-process struct every provider must
populate. It's intentionally game-agnostic: translate your title's native units/enums
into these conventions rather than passing raw values through. The struct is grouped by
the protocol packet each block maps to (`PKT_SESSION_ID`, `PKT_SESSION`, `PKT_TYRES`,
`PKT_POWERTRAIN`, `PKT_ELECTRONICS`); `ACCProvider::Poll` is the reference for how a real
game's fields land in each one.

Three enums accompany the struct — translate your title's native values into these rather
than passing raw ints through:

- `session_type_t` — `SESSION_UNKNOWN` (`-1`), `SESSION_PRACTICE`, `SESSION_QUALIFY`, `SESSION_RACE`, `SESSION_HOTLAP`.
- `tyre_position_t` — the per-corner array index order: `FL=0`, `FR=1`, `RL=2`, `RR=3`. Every `[4]` field below uses it.
- `tyre_compound_t` — `TYRE_UNKNOWN` (`-1`), `TYRE_SLICKS`, `TYRE_WET`, `TYRE_INTERMEDIATE`.

| Group (packet) | Field | Type | Convention |
|---|---|---|---|
| Session Identity (`PKT_SESSION_ID`) | `track_name` / `car_model` | `char[24]` | null-terminated string; must fit in 24 bytes incl. terminator (ACC converts its wide shared-memory strings via `CopyWideToNarrow`) |
| | `session_type` | `session_type_t` | map your game's session enum onto the values above |
| Session & Timing (`PKT_SESSION`) | `delta_time_ms` | `int` | delta to reference lap, ms (ACC derives it as `current_sector - last_sector`) |
| | `current_lap_time_ms` / `best_lap_time_ms` / `last_lap_time_ms` | `int` | milliseconds |
| | `current_sector_time_ms` / `last_sector_time_ms` | `int` | milliseconds |
| | `current_lap` / `total_laps` | `int` | completed laps / race lap count |
| | `position` / `total_cars` | `int` | 1-based race position, grid size |
| Tyres (`PKT_TYRES`) | `tyre_pressure[4]` | `float` | per-corner (`tyre_position_t` order), game-reported pressure units |
| | `tyre_temp[4]` | `float` | per-corner core temperature, °C |
| | `tyre_compound` | `tyre_compound_t` | **not yet wired up** in `ACCProvider` (set to `TYRE_UNKNOWN`); map it if your game exposes the fitted compound |
| Powertrain (`PKT_POWERTRAIN`) | `rpm` | `int` | engine RPM |
| | `gear` | `int` | `-1`=R, `0`=N, `1..N`=forward gears (**not** the raw 0=R/1=N/2=1st scheme many sims use — see `ACCProvider::Poll`, which subtracts 1) |
| | `speed` | `float` | km/h |
| | `throttle` / `brake` / `clutch` | `float` | `0.0`–`1.0` |
| | `fuel_remaining` | `float` | liters (game-reported units) |
| | `fuel_per_lap` | `float` | liters consumed per lap |
| | `laps_remaining_on_fuel` | `float` | estimated laps left on current fuel |
| | `water_temp` / `oil_temp` | `float` | °C (`oil_temp` is **not yet wired up** in `ACCProvider` — hardcoded to `999`) |
| Electronics & Setup (`PKT_ELECTRONICS`) | `ignition` / `starter_engaged` / `pit_limiter` / `headlights_on` | `bool` | on/off — coerce from whatever truthy signal your game gives (ACC uses `!= 0`); `headlights_on` is **not yet wired up** in `ACCProvider` |
| | `abs_working` / `tc_working` | `bool` | *intervention active this instant* — ACC coerces from `abs`/`tc > 0.0f`, distinct from the level settings below |
| | `abs_level` / `tc_level` | `int` | driver-facing setting index (`0`=off, `1..N`=level), not intervention strength |
| | `engine_map` | `int` | driver-facing engine map index |
| | `brake_temp[4]` | `float` | per-corner (`tyre_position_t` order), °C |

If your game exposes data with no equivalent field here, either leave it unmapped (talk
to whoever owns `telemetry_protocol.h` before extending the struct — it's shared with
firmware and the packer) or extend `NormalizedTelemetry` deliberately, updating this
table.

## Step-by-step: adding a new provider

Using `acc_provider/` as the reference implementation:

1. **Create a directory** next to `acc_provider/`, e.g. `telemetry_exporter/iracing_provider/`.

2. **Write the header.** Subclass `IGameProvider`, hold whatever connection state you
   need as private members (a shared-memory reader, a socket, a file handle, ...):

   ```cpp
   // iracing_provider.h
   #pragma once
   #include "game_provider/game_provider.h"

   class IRacingProvider : public IGameProvider {
    public:
     IRacingProvider();
     bool Connect();
     bool Poll(NormalizedTelemetry& out);
     const char* Name() const;

    private:
     // your connection/session state
   };
   ```

3. **Implement `.cpp`.** Map your game's native fields onto `NormalizedTelemetry` per
   the table above. Keep unit/index conversions inline and commented (see how
   `acc_provider.cpp` documents the gear-index shift) — the *why* of a conversion is
   easy to lose otherwise.

4. **Add `CMakeLists.txt`**, mirroring `acc_provider/CMakeLists.txt`:

   ```cmake
   add_library(iracing_provider
       iracing_provider.h
   )
   target_sources(iracing_provider PRIVATE iracing_provider.cpp)
   target_include_directories(iracing_provider PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
   target_link_libraries(iracing_provider PRIVATE game_provider utils)

   set_target_properties(iracing_provider PROPERTIES LINKER_LANGUAGE CXX)
   ```

   Link `game_provider` (pulls in `core` for `NormalizedTelemetry`) and `utils` if you
   reuse `SharedMemReader<T>` or add a new reader helper there.

5. **Register the subdirectory** in `telemetry_exporter/CMakeLists.txt`:

   ```cmake
   add_subdirectory(iracing_provider)
   ```

   and link the new target into the `telemetry_exporter` executable:

   ```cmake
   target_link_libraries(telemetry_exporter
       PRIVATE
       game_provider
       telemetry_provider
       acc_provider
       iracing_provider   # add this
       core
       telemetry_packer
   )
   ```

6. **Wire it into `main.cpp`** (or make the provider selectable at runtime, if you're
   adding multi-game support — `main.cpp` currently hardcodes `ACCProvider`):

   ```cpp
   IRacingProvider iracing;
   if (!iracing.Connect()) {
     std::cerr << "Could not connect to iRacing." << std::endl;
   }
   TelemetryProvider telemetry(&iracing, nullptr);
   ```

7. **Build and run** (`make build-exporter` from repo root, or `cmake --build build-exporter`
   directly — see `telemetry_exporter/CLAUDE.md`) with the game running to verify
   `Connect()`/`Poll()` behave, then with the game closed to verify graceful `false`
   returns.

## Reading raw game memory safely

If your game exposes shared memory (ACC, most simracing titles on Windows do), reuse
`SharedMemReader<T>` (`utils/shmem_reader.cpp`) rather than reimplementing
`OpenFileMappingW`/`MapViewOfFile`:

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
  `acc_provider/acc_shmem.h` — don't leak them into `core/normalized_telemetry.h` or
  `game_provider/game_provider.h`.
- Don't add game-specific branching to `TelemetryProvider`, `TelemetryPacker`, or
  `Serial` — if you need new behavior there, it belongs behind a `NormalizedTelemetry`
  field or a new provider-side conversion, not an `if (Name() == "iRacing")` check.

## Debugging without hardware

`main.cpp` currently runs `TelemetryProvider` with `serial = nullptr`, which makes
`Tick()` print `Speed`/`Lap`/`ABS` to the console every frame instead of writing to a
COM port — a quick way to sanity-check a new provider's `Poll()` mapping before wiring
up serial output or the physical dashboard at all.
