# Portable Libraries Out of the Firmware Tree — Functional Specification

| | |
|---|---|
| Status | Draft |
| Issue | #68 |
| Scope | Repository layout and build: firmware, simulation, host tests, telemetry exporter, CI, docs |
| Depends on | #67 (CMake presets, tests link component targets), merged in `977a970` |
| Followed by | #69 (dash_app). #70 (cleanup) items 2 and 3 are easier after this. |
| Technical counterpart | [TECHNICAL-SPEC.md](TECHNICAL-SPEC.md) |

---

## 1. Problem

The repository has three consumers of the portable C libraries (`telemetry`,
`render_engine`, `skin_engine`): the firmware, the desktop simulation and the
host tests. The exporter is a fourth consumer of the protocol header. Today all of them
live in `fw/components/`, next to the board drivers (`gpio`, `i2c`,
`io_extension`, `rgb_lcd_port`, `lvgl_port`, `sd`, `touch`). The folder layout
says these libraries belong to the firmware. In practice the firmware is only one of
their users, and every other part of the repo reaches into the firmware tree:

| Consumer | How it reaches into `fw/` |
|---|---|
| Simulation | `cmake/SharedLibraries.cmake` adds `fw/components/{telemetry,render_engine,skin_engine}` |
| Simulation | `simulation/lv_conf.h` includes `../fw/lv_conf.h` |
| Host tests | `tests/CMakeLists.txt` adds the same three component directories |
| Exporter | `telemetry_exporter/CMakeLists.txt` points an include path at `../fw/components/telemetry` to get one header |

The placement causes three more problems:

1. **The consumers supply the libraries' platform shim.** The libraries
   include `esp_compat.h`, but the header lives in the consumers:
   `simulation/include/esp_compat.h` and `tests/stubs/esp_compat.h`. The
   simulation build injects `simulation/include` into the libraries so they
   compile at all. The two copies already differ in one deliberate way (the
   test clock is frozen at 0), but that difference is expressed as a
   fork of the whole header.
2. **A portable library depends on a board driver.** `skin_engine` `REQUIRES
   lvgl_port` in the IDF build only to take the LVGL lock under
   `#ifdef ESP_PLATFORM`. A portable library should not know which LVGL port
   the board uses.
3. **The exporter depends on a whole component to get one header.** It needs only
   `telemetry_protocol.h`, but it pulls the include path of the whole
   `telemetry` component.

## 2. Goals

1. The portable libraries live in a top-level `libs/` directory that no
   consumer owns. Each consumer takes them from the same place.
2. `fw/components/` holds only board-specific components.
3. One `esp_compat.h`. The frozen test clock becomes an opt-in switch.
4. `skin_engine` has no dependency on the board's LVGL port. The caller
   supplies the lock.
5. The protocol header is a library of its own, which the firmware's
   `telemetry` and the exporter link.
6. Every build keeps working: `idf.py build`, the simulation, the host tests,
   the exporter. CI verifies all four.

## 3. Non-goals

- Behaviour changes. The dash, the simulation and the exporter behave exactly
  as before. No protocol change, no change to the skin format, no change to rendering.
- New tests beyond what the frozen-clock switch and the lock injection need.
- A shared definition of the `.trec` recording format. The `libs/protocol/`
  directory is where it will go, but writing it is #70.
- Extracting the dash application (#69).
- The items under *To decide* (§7) unless they are explicitly accepted.

## 4. Concepts

| Term | Meaning |
|---|---|
| **Portable library** | C99 code with no dependency on ESP-IDF APIs (other than through `esp_compat`) or on a board driver. Builds under ESP-IDF and under desktop CMake. |
| **Board component** | An ESP-IDF component that drives this board's hardware (LCD, touch, SD, I/O expander, LVGL port). Firmware-only. |
| **`libs/`** | The top-level home of the portable libraries: `protocol`, `esp_compat`, `telemetry`, `render_engine`, `skin_engine`. |
| **`esp_compat`** | The ESP-IDF shim (error codes, logging, `heap_caps_*`, `esp_timer_get_time`) for off-target builds. No-op under `ESP_PLATFORM`. |
| **Frozen clock** | `esp_timer_get_time()` always returns 0. Opt-in for tests, so timing-based counters can't make them flaky. |
| **LVGL lock ops** | A lock/unlock pair the caller hands to `skin_engine`. Firmware: `lvgl_port_lock` / `lvgl_port_unlock`. Simulation and tests: none, because LVGL runs on the caller's thread. |

## 5. Functional requirements

### Layout

- **FR-1** `libs/` exists at the repository root and contains `protocol/`,
  `esp_compat/`, `telemetry/`, `render_engine/` and `skin_engine/`.
- **FR-2** `fw/components/` contains only board components: `gpio`, `i2c`,
  `io_extension`, `lvgl_port`, `rgb_lcd_port`, `sd`, `touch`.
- **FR-3** The move keeps each file's history (`git mv`). There are no copies. Each file exists
  in exactly one place.

### Consumers

- **FR-4** The firmware build picks up `libs/` as extra component directories.
  `fw/main` keeps requiring the libraries by their component names
  (`telemetry`, `render_engine`, `skin_engine`), so no new names appear.
- **FR-5** The simulation, the host tests and the exporter take the libraries
  from `libs/`. No build file or source file outside `fw/` references a path
  under `fw/` (see §6 for the exact scope).
- **FR-6** No consumer injects its own include directory into a library to
  make the library compile.

### `esp_compat`

- **FR-7** Exactly one `esp_compat.h` exists in the repository, in
  `libs/esp_compat/`.
- **FR-8** Under `ESP_PLATFORM` it is a no-op. Off-target, its
  `esp_timer_get_time()` is monotonic by default.
- **FR-9** Defining `ESP_COMPAT_FROZEN_CLOCK` makes `esp_timer_get_time()`
  return 0. The host tests define it. The simulation does not.
- **FR-10** The host tests behave as they do today: the render-engine debug
  counters see a frozen clock, and the event counters stay meaningful.

### LVGL lock

- **FR-11** `skin_engine` does not `REQUIRES lvgl_port` and does not call any
  `lvgl_port_*` function. It has no `#ifdef ESP_PLATFORM` lock blocks.
- **FR-12** The caller of `skin_engine` provides the LVGL lock/unlock pair at
  init. If the caller provides no pair, the lock steps do nothing.
- **FR-13** The firmware passes `lvgl_port_lock` / `lvgl_port_unlock`. The
  simulation passes nothing.
- **FR-14** The firmware still holds the LVGL lock around every skin build and
  every skin switch, at boot and for `SET_SKIN` / `RELOAD_SKIN`.

### Protocol

- **FR-15** `telemetry_protocol.h` is a header-only library (`protocol`).
  The `telemetry` library and the exporter both link it.
- **FR-16** The exporter does not depend on the `telemetry` component to build.

### Documentation

- **FR-17** README's *Project Structure*, CLAUDE.md's *Architecture* section,
  `telemetry_exporter/CLAUDE.md` and the component paths in `docs/` are
  updated to the new layout.

## 6. Non-functional requirements

- **NFR-1 Behaviour.** The firmware image is functionally identical. The only
  code change in `skin_engine` is where the lock comes from. Rendering, parsing
  and the protocol are untouched.
- **NFR-2 Reviewability.** The diff is mostly renames. Code changes are limited
  to the build files, `esp_compat.h`, the `skin_engine` lock and its callers.
  Renames and code edits go in separate commits, so `git log --follow` and the
  review both stay readable.
- **NFR-3 Scope of "nothing outside `fw/` references `fw/`".** The rule covers build
  files, sources, headers and editor configuration. It does not cover firmware-only steps that
  legitimately point at the firmware: the CI firmware job (`working-directory:
  fw`, `fw/dependencies.lock`, `fw/build/…`), the README's
  `cd fw/ && idf.py build`, and docs that describe board drivers or
  `fw/main`.
- **NFR-4 CI.** All existing jobs (host tests, simulation, firmware, exporter)
  pass unchanged in what they run. Only paths change.

## 7. To decide

These are the issue's open questions. Each has a recommendation. The technical spec
assumes the recommendation and says what changes if it is not taken.

| # | Question | Recommendation | Why |
|---|---|---|---|
| D-1 | Rename `fw/` to `firmware/` in the same PR? | **No.** Do it in a separate PR, if at all. | It touches CI (working directory, cache key, artifact paths), README and every doc. Combined with the library move, the diff would no longer read as "libraries moved". |
| D-2 | Prefix the board components with `board_` (`board_gpio`, `board_sd`, …)? | **No, not in this PR.** | This PR does not touch these components. They stay where they are. Renaming them changes every `REQUIRES` in `fw/main` and between the drivers. The name clash with ESP-IDF (`esp_driver_gpio`) is real, but it is a separate change. |
| D-3 | Move `fw/lv_conf.h` to `libs/`? | **Yes.** | `simulation/lv_conf.h` includes `../fw/lv_conf.h`, so FR-5 cannot be met otherwise. The LVGL configuration is shared by two consumers, just like the libraries. |

## 8. Acceptance criteria

From the issue, with the requirement each one maps to:

- [ ] `fw/components/` contains only board components. `telemetry`,
      `render_engine`, `skin_engine`, `esp_compat` and `protocol` live under
      `libs/`. (FR-1, FR-2)
- [ ] Nothing outside `fw/` references a path under `fw/`, within the scope of NFR-3. (FR-5)
- [ ] Exactly one `esp_compat.h` exists, and the tests still run with a frozen
      clock. (FR-7–FR-10)
- [ ] `skin_engine` has no `REQUIRES lvgl_port` and no `lvgl_port_*` call.
      The firmware still takes the LVGL lock around a skin switch, **verified on
      hardware**: `SET_SKIN` and `RELOAD_SKIN` while telemetry is streaming,
      with no crash, tearing or stuck screen. (FR-11–FR-14)
- [ ] `idf.py build`, the simulation build, `make test` and the exporter build
      all pass in CI. (NFR-4)
- [ ] README's *Project Structure*, CLAUDE.md's *Architecture* section and the
      component paths in `docs/` are updated. (FR-17)

## 9. Manual verification on hardware

1. Flash the firmware and boot with an SD card that holds at least two skins.
2. Start the exporter and stream telemetry from a game or from a `.trec` replay.
3. From the exporter console, send `SET_SKIN <other>`, then `RELOAD_SKIN`, then
   `SET_SKIN <original>`. Repeat a few times.
4. Expected: each switch completes, values keep updating on the new skin, no
   watchdog reset, no LVGL assertion, no screen that stays blank. The
   per-switch log line in `fw/main/main.c` (`<what>: <result> in <n> ms … |
   PSRAM free … | stack min free …`) reports timing and heap figures similar
   to those on `main`.
5. `SET_SKIN <missing>` is still rejected, and the current skin stays on screen.
