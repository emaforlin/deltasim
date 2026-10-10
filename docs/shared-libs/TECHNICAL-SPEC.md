# Portable Libraries Out of the Firmware Tree — Technical Specification

| | |
|---|---|
| Status | Draft |
| Issue | #68 |
| Implements | [FUNCTIONAL-SPEC.md](FUNCTIONAL-SPEC.md) (FR-x / NFR-x / D-x references below point there) |
| Components | `telemetry`, `render_engine`, `skin_engine`, new `protocol` and `esp_compat`, `fw/main`, `simulation`, `tests`, `telemetry_exporter`, `cmake/` |
| Protocol impact | **None.** `telemetry_protocol.h` moves without any change to its content. |
| Assumes | D-1 = no rename of `fw/`, D-2 = no `board_` prefix, D-3 = `lv_conf.h` moves to `libs/` |

---

## 1. Current state

| Piece | Where | State |
|---|---|---|
| Libraries | `fw/components/{telemetry,render_engine,skin_engine}` | Dual-mode CMakeLists (`if(DEFINED IDF_PATH)`). On the desktop they define `telemetry`, `render_engine_core`, `skin_engine_core`, plus `render_engine` / `skin_engine` when a `lvgl` target exists, and `render_engine_add_library()`. |
| Simulation wiring | `cmake/SharedLibraries.cmake` | `add_subdirectory(fw/components/…)` ×3. L38: `target_include_directories(render_engine PRIVATE simulation/include)`. L58: `target_include_directories(skin_engine_core PUBLIC simulation/include)`. |
| Test wiring | `tests/CMakeLists.txt` L52-62 | `add_subdirectory("${REPO_ROOT}/fw/components/…")` when the target does not exist yet. `skin_engine_core` gets `host_stubs` (lvgl.h, esp_log.h, esp_compat.h). |
| Exporter wiring | `telemetry_exporter/CMakeLists.txt` L33-38 | Its own `telemetry_protocol` INTERFACE target with include dir `../fw/components/telemetry`. Linked by `console` and `telemetry_packer`. |
| `esp_compat.h` | `simulation/include/`, `tests/stubs/` | Two copies. The only difference is `esp_timer_get_time()`: `CLOCK_MONOTONIC` in the simulation copy, `return 0` in the test copy. `tests/stubs/esp_log.h` includes it. |
| LVGL lock in `skin_engine` | `skin_engine.c` L16-24, L300-313 | `#include "lvgl_port.h"` under `ESP_PLATFORM`. `lvgl_port_lock(-1)` / `lvgl_port_unlock()` around `skin_engine_build_ui()` **only inside `skin_engine_load()`**. |
| `REQUIRES lvgl_port` | `fw/components/skin_engine/CMakeLists.txt` L9 | Exists only for the lock above. |
| `lv_conf.h` | `fw/lv_conf.h` | Picked up through `include_directories(${CMAKE_CURRENT_SOURCE_DIR})` in `fw/CMakeLists.txt`. `simulation/lv_conf.h` wraps it with `#include "../fw/lv_conf.h"`. |
| IDF host test | `fw/components/skin_engine/host_test/` | An IDF project that calls `skin_engine_init()` + `skin_engine_load()`. Its `EXTRA_COMPONENT_DIRS` uses `../../render_engine` and `../../telemetry`. It is not part of CI. |

### Who actually takes the LVGL lock today

This determines how risky the lock change is, so it is worth spelling out:

| Path | Lock taken by |
|---|---|
| Firmware boot: `skin_engine_load_assets()` (before LVGL), then `skin_engine_build_ui()` | `fw/main/main.c` L467, `lvgl_port_lock(-1)` |
| Firmware `SET_SKIN` / `RELOAD_SKIN`: `skin_engine_stage()` + `skin_engine_commit()` | The render loop, `fw/main/main.c` L522. `dispatch_system_command()` runs with the lock held (comment at L240). |
| Simulation: `skin_engine_switch()` / `skin_engine_reload()` | No lock. LVGL runs on the main thread. |
| `skin_engine_load()` | **`skin_engine` itself**, and only under `ESP_PLATFORM`. The only caller is the IDF `host_test`. |

So the firmware's skin switch **does not go through** the `lvgl_port_*`
calls that `skin_engine` makes. FR-14 holds because of `main.c`, and it keeps
holding after the change. The injected lock only changes `skin_engine_load()`.
`lvgl_port_lock` uses a recursive mutex (`xSemaphoreTakeRecursive`), so
an extra lock taken inside an already-locked section is safe.

## 2. Target layout

```
libs/                       no CMakeLists.txt of its own (see below)
  lv_conf/
    lv_conf.h               moved from fw/lv_conf.h (D-3). Not a component, no CMakeLists.txt
  protocol/
    CMakeLists.txt          dual-mode, header-only
    telemetry_protocol.h    moved from fw/components/telemetry/
  esp_compat/
    CMakeLists.txt          dual-mode, header-only
    include/esp_compat.h    merged from the two copies
  telemetry/                moved from fw/components/telemetry/ (minus the protocol header)
  render_engine/            moved from fw/components/render_engine/ (Kconfig included)
  skin_engine/              moved from fw/components/skin_engine/ (Kconfig and host_test/ included)
fw/
  CMakeLists.txt            + EXTRA_COMPONENT_DIRS ../libs, lv_conf include dir
  components/               gpio i2c io_extension lvgl_port rgb_lcd_port sd touch
  main/
```

ESP-IDF handles an `EXTRA_COMPONENT_DIRS` entry in one of two ways. If the
entry contains a `CMakeLists.txt`, IDF registers the entry itself as **one**
component. Otherwise it registers every immediate subdirectory that has a
`CMakeLists.txt`. So `libs/` must **not** get a `CMakeLists.txt`, or the
firmware would stop finding the libraries. The desktop list of libraries
lives in `cmake/SharedLibraries.cmake` instead (§3.5). `libs/lv_conf/` has no
`CMakeLists.txt`, so the scan skips it.

### Component and target names

| Library | IDF component | Desktop target | Alias |
|---|---|---|---|
| protocol | `protocol` | `protocol` (INTERFACE) | `SimRacing::Protocol` |
| esp_compat | `esp_compat` | `esp_compat` (INTERFACE) | `SimRacing::EspCompat` |
| telemetry | `telemetry` | `telemetry` | `SimRacing::Telemetry` (unchanged) |
| render_engine | `render_engine` | `render_engine_core`, `render_engine` | unchanged |
| skin_engine | `skin_engine` | `skin_engine_core`, `skin_engine` | unchanged |

Neither `protocol` nor `esp_compat` collides with an ESP-IDF component name
(IDF has `protocomm`, not `protocol`). Component names are the directory
names, so `fw/main`'s `REQUIRES` does not change (FR-4).

## 3. Design

### 3.1 `protocol` (FR-15, FR-16)

`libs/protocol/CMakeLists.txt`:

```cmake
if(DEFINED IDF_PATH)
    idf_component_register(INCLUDE_DIRS ".")
else()
    add_library(protocol INTERFACE)
    add_library(SimRacing::Protocol ALIAS protocol)
    target_include_directories(protocol INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")
endif()
```

- The header stays flat (`#include "telemetry_protocol.h"`), so no source
  changes. It stays C/C++ compatible as it is today.
- `telemetry` (IDF): `REQUIRES protocol`. `telemetry_consumer.h` includes the
  protocol header, so the dependency is public.
- `telemetry` (desktop): `target_link_libraries(telemetry PUBLIC SimRacing::Protocol)`.
  `telemetry_protocol.h` is removed from its `FILE_SET HEADERS`.
- Exporter: the local `telemetry_protocol` INTERFACE target is replaced by
  ```cmake
  if(NOT TARGET SimRacing::Protocol)
      add_subdirectory("${EXPORTER_ROOT}/../libs/protocol" libs/protocol)
  endif()
  ```
  `console` and `telemetry_packer` link `SimRacing::Protocol`
  instead of `telemetry_protocol`. These are the only two users.
- `trec_format.h` belongs here later (#70). It is not part of this change.

### 3.2 `esp_compat` (FR-7 – FR-10)

`libs/esp_compat/CMakeLists.txt`:

```cmake
if(DEFINED IDF_PATH)
    # The header is a no-op under ESP_PLATFORM; registered so that the
    # component scan of libs/ finds a valid component.
    idf_component_register(INCLUDE_DIRS "include")
else()
    add_library(esp_compat INTERFACE)
    add_library(SimRacing::EspCompat ALIAS esp_compat)
    target_include_directories(esp_compat INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
endif()
```

Header: the simulation copy, with only the timer stub changed:

```c
#ifdef ESP_COMPAT_FROZEN_CLOCK
/* Always 0: the render engine's cost counters accumulate deltas of this, so a
 * frozen clock keeps timings out of the tests entirely. */
static inline int64_t esp_timer_get_time(void) { return 0; }
#else
static inline int64_t esp_timer_get_time(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}
#endif
```

`#include <time.h>` stays outside the `#ifdef`, which is harmless.

Who links it (desktop):

| Target | Link | Why |
|---|---|---|
| `render_engine_core` | none | `render_formatters.c` and the headers do not include it. |
| `render_engine_add_library()` libs | `PRIVATE SimRacing::EspCompat` | Only `render_engine.c` and `render_debug.c` include it. |
| `skin_engine_core`, `skin_engine` | `PUBLIC SimRacing::EspCompat` | `skin_engine.h`, `skin_assets.h`, `skin_catalog.h` include it. |
| `telemetry` | none | `telemetry_consumer.c` does not include it. It uses its own `ESP_PLATFORM` / pthread split. |

On IDF the libraries do **not** `REQUIRES esp_compat`. Every include of
`esp_compat.h` is in an `#else` branch of `#ifdef ESP_PLATFORM`, so the header is
never reached on the target. Adding the requirement would only add an
include path.

Frozen clock in tests: `tests/CMakeLists.txt`

```cmake
add_library(host_stubs INTERFACE)
target_include_directories(host_stubs INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/stubs")
target_link_libraries(host_stubs INTERFACE SimRacing::EspCompat)
target_compile_definitions(host_stubs INTERFACE ESP_COMPAT_FROZEN_CLOCK)
```

- Every stub build (`render_engine_debug`, `render_engine_release`,
  `iracing_provider_stubbed`, and the `skin_engine_core` the tests add) already
  links `host_stubs`, so all of them get the frozen clock.
- `tests/stubs/esp_log.h` keeps `#include "esp_compat.h"`, which is now resolved through
  the `esp_compat` target.
- Under the `sim-test` preset, `skin_engine_core` and `render_engine_core` are
  the simulation's (real clock). This matches today's behaviour: only the
  `render_engine_{debug,release}` builds use the clock in tests, and those
  are built in `tests/` with `host_stubs`. The functions are `static inline`, so
  two clock definitions in one executable cause no ODR issue.
- Delete `tests/stubs/esp_compat.h` and `simulation/include/esp_compat.h`.
  `simulation/include/` keeps `telemetry_injector.h`.

### 3.3 LVGL lock injection (FR-11 – FR-14)

New type in `skin_engine.h`:

```c
/** LVGL lock supplied by the caller. Either both or neither member is set.
 *  The firmware passes its LVGL port's lock; a caller that runs LVGL on its
 *  own thread (simulation, tests) passes NULL to skin_engine_init(). */
typedef struct {
	bool (*lock)(int timeout_ms); /**< timeout < 0 waits forever */
	void (*unlock)(void);
} skin_engine_lock_ops_t;
```

The signature matches `lvgl_port_lock(int)` / `lvgl_port_unlock(void)`
exactly, so the firmware passes the functions with no wrapper.

`skin_engine_t` gains a `skin_engine_lock_ops_t lock;` member (copied by value).

API change:

```c
esp_err_t skin_engine_init(skin_engine_t *engine, render_engine_t *render,
                           const char *skin_dir, const skin_engine_lock_ops_t *lock);
```

- `lock == NULL`: the members stay zeroed and the lock steps do nothing.
- Exactly one of `lock->lock` / `lock->unlock` set: `ESP_ERR_INVALID_ARG`.

Implementation in `skin_engine.c`:

```c
static void engine_lock(skin_engine_t *engine) {
	if (engine->lock.lock) {
		engine->lock.lock(-1);
	}
}
static void engine_unlock(skin_engine_t *engine) {
	if (engine->lock.unlock) {
		engine->lock.unlock();
	}
}
```

`skin_engine_load()` calls these instead of the `#ifdef ESP_PLATFORM`
blocks. `#include "lvgl_port.h"` is removed. The FreeRTOS includes stay:
`vTaskDelay` in the font loop is an IDF API, not a board driver.

The lock remains **only** in `skin_engine_load()`. The other entry points
(`build_ui`, `commit`, `switch`, `reload`, `show_error`, `show_screen`)
keep their documented contract that the *caller* holds the lock. This change does not
move any locking responsibility. Any wider change belongs with #69.

`skin_engine/CMakeLists.txt` (IDF): remove `lvgl_port` from `REQUIRES`.

Callers:

| Caller | Change |
|---|---|
| `fw/main/main.c` L444 | `static const skin_engine_lock_ops_t lvgl_lock = {lvgl_port_lock, lvgl_port_unlock};` and pass `&lvgl_lock`. Its own `lvgl_port_lock` calls at L467 and L522 stay as they are. |
| `simulation/src/main.c` L347 | Pass `NULL`. |
| `simulation/tests/test_skin_switch.c` L235 | Pass `NULL`. Add two tests: `skin_engine_init()` with a half-set ops struct returns `ESP_ERR_INVALID_ARG`, and `skin_engine_load()` takes the injected lock exactly once. |
| `libs/skin_engine/host_test/main/test_skin_engine.c` | Pass `NULL`. |

Comments that name `lvgl_port_init()` / `lvgl_port_lock()` in
`skin_engine.h`, `skin_engine.c`, `render_engine.h` and `render_debug.h` are
reworded to "LVGL init" / "the LVGL lock", because a portable library should not name a
board component, even in a comment.

### 3.4 Firmware build (FR-4)

`fw/CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.16)

# The portable libraries (telemetry, render_engine, skin_engine, protocol,
# esp_compat) live outside the firmware tree, in libs/.
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../libs")

# lv_conf.h, shared with the simulation.
include_directories("${CMAKE_CURRENT_LIST_DIR}/../libs/lv_conf")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(fw)
```

- `include_directories()` before `project()` is what the current file does for
  `fw/lv_conf.h`. It reaches the managed `lvgl/lvgl` component the same way.
- The Kconfig files of `render_engine` and `skin_engine` travel with their
  components, so `menuconfig` and `sdkconfig` keys (`CONFIG_RENDER_ENGINE_DEBUG`,
  `CONFIG_SKIN_ENGINE_ROOT`, `CONFIG_SKIN_ENGINE_DEFAULT_SKIN`) do not change.
- `fw/dependencies.lock` is unaffected. Only managed components are listed there.

### 3.5 Desktop builds (FR-5, FR-6)

`cmake/SharedLibraries.cmake` lists the libraries in dependency order. It
does not live in a `libs/CMakeLists.txt`, for the reason given in §2:

```cmake
include_guard(GLOBAL)

# simracing_add_lib(<dir> <target>): add libs/<dir> unless <target> exists.
function(simracing_add_lib dir target)
    if(NOT TARGET ${target})
        add_subdirectory("${SIMRACING_LIBS_DIR}/${dir}" "${CMAKE_BINARY_DIR}/libs/${dir}")
    endif()
endfunction()

simracing_add_lib(protocol      SimRacing::Protocol)
simracing_add_lib(esp_compat    SimRacing::EspCompat)
simracing_add_lib(telemetry     SimRacing::Telemetry)
simracing_add_lib(render_engine SimRacing::RenderEngineCore)
simracing_add_lib(skin_engine   SimRacing::SkinEngineCore)
```

- **Root / simulation.** `include(SharedLibraries)`, plus the
  `RENDER_ENGINE_DEBUG` option. Both `target_include_directories(…
  simulation/include)` lines are deleted (FR-6).
- **`simulation/lv_conf.h`**: `#include "../libs/lv_conf/lv_conf.h"`.
- **Tests.** The three `if(NOT TARGET …) add_subdirectory(fw/components/…)` blocks
  become one block:
  ```cmake
  if(NOT TARGET SimRacing::SkinEngineCore)
      include(${REPO_ROOT}/cmake/SharedLibraries.cmake)
      target_link_libraries(skin_engine_core PUBLIC host_stubs)
  endif()
  ```
  The per-library guard covers the exporter preset with tests on. There the
  exporter has already added `protocol`, but not the other libraries.
- **Exporter.** See §3.1. Standalone (`cmake -S telemetry_exporter`) and under
  the root, `SimRacing::Protocol` is defined exactly once thanks to the `if(NOT TARGET)`
  guard. The root must add `libs/` before `telemetry_exporter/` when both are
  on. It already does: `BUILD_SIMULATION` comes first.
- **Root `CMakeLists.txt` L93** comment: "from fw/components/" → "from libs/".

### 3.6 IDF host test

`libs/skin_engine/host_test/CMakeLists.txt` keeps the relative paths
(`../../render_engine`, `../../telemetry`), which still resolve after the move,
and adds `../../protocol` (now required by `telemetry`). It does not need
`lvgl_port` anymore. That dependency was unresolvable from here anyway, so
this change probably *fixes* the host test rather than breaking it. It is not in CI.
Building it once by hand is a nice-to-have, not an acceptance criterion. If it
does not build for unrelated reasons, record that in #70 rather than fix it here.

### 3.7 Tooling and docs (FR-17)

| File | Change |
|---|---|
| `README.md` *Project Structure* | New tree with `libs/` (see §2). L209: protocol path → `libs/protocol/telemetry_protocol.h`. |
| `CLAUDE.md` *Architecture* | "Sources shared components directly from `fw/components/`" → `libs/`. Mention `esp_compat`, `protocol`, `EXTRA_COMPONENT_DIRS`, the frozen-clock define and the lock ops. Path of `telemetry_protocol.h` in *Telemetry protocol*. `lv_conf.h` path. |
| `telemetry_exporter/CLAUDE.md` L28 | Protocol path → `libs/protocol/`. |
| `docs/skin-switch/TECHNICAL_SPEC.md` | 8 occurrences of `fw/components/{telemetry,skin_engine,render_engine}` → `libs/…`. |
| `docs/lcd-boot-investigation.md` L120 | `skin_engine.c` path → `libs/`. L117-119 (board drivers) stay. |
| `.vscode/c_cpp_properties.json` | Add `libs/*/include`, `libs/*`. Keep `fw/components/*/include` for the board drivers. |
| `.github/workflows/ci.yaml` | No change expected. The firmware job runs in `fw/`, and `libs/` is reached through `EXTRA_COMPONENT_DIRS`. Check for `paths:` filters: there are none today. |

`telemetry_exporter/compile_commands.json` is a generated file that is
checked in. Delete it with the cleanup (#70) rather than edit it.

## 4. Commit plan (NFR-2)

1. **`git mv` only.** Move the three libraries to `libs/`. Move `fw/lv_conf.h` to
   `libs/lv_conf/`, and `telemetry_protocol.h` to `libs/protocol/`. Update the
   build paths (`fw/CMakeLists.txt`, `SharedLibraries.cmake`, `tests/`, exporter,
   `simulation/lv_conf.h`, host_test) just enough to build. No code edits.
2. **`protocol` library.** Add its CMakeLists. `telemetry` and the exporter link it.
   Delete the exporter's local target.
3. **`esp_compat` library.** Merge the header with `ESP_COMPAT_FROZEN_CLOCK`. Wire it
   into the libraries and `host_stubs`. Delete both copies, and delete the
   `simulation/include` injection.
4. **Lock injection.** Add `skin_engine_lock_ops_t`, the `skin_engine_init()` parameter
   and the callers. Remove `lvgl_port` from `REQUIRES`. Reword the comments. Add the new test.
5. **Docs.** README, both CLAUDE.md files, `docs/`, `.vscode`.

Each commit builds all four targets on its own.

## 5. Verification

| Check | How | Criterion |
|---|---|---|
| Layout | `ls fw/components libs` | AC-1 |
| No `fw/` references | `git grep -n 'fw/' -- ':!fw' ':!docs/lcd-boot-investigation.md' ':!.github' ':!README.md'`, then review what is left by hand against NFR-3 | AC-2 |
| One `esp_compat.h` | `git ls-files '*esp_compat.h'` → exactly `libs/esp_compat/include/esp_compat.h` | AC-3 |
| Frozen clock in tests | `cmake --workflow --preset host-tests`. `test_render_bindings` and `test_render_bindings_release` pass, and their cost counters are 0 | AC-3 |
| No board dependency | `git grep -n 'lvgl_port' libs/` → no hits (code or comments) | AC-4 |
| Lock on hardware | Functional spec §9 | AC-4 |
| Builds | CI: host tests, `sim-test`, firmware (`idf.py build`), exporter | AC-5 |
| ASan | `cmake --workflow --preset sim-test-asan` on Linux | NFR-1 |
| Firmware unchanged | Compare `idf.py size-components` with `main`. The figures for `skin_engine`, `render_engine` and `telemetry` should match within a few bytes (the lock ops struct and two pointer checks) | NFR-1 |

## 6. Risks

| Risk | Mitigation |
|---|---|
| ESP-IDF picks up an unexpected directory under `libs/` as a component, or `libs/` as a whole. | Only directories with a `CMakeLists.txt` are registered. `lv_conf/` has none. `host_test/` is nested one level deeper (`libs/skin_engine/host_test`), so it is not scanned. `libs/` itself has no `CMakeLists.txt` (§2), and CLAUDE.md says so. |
| `lv_conf.h` is not found by the managed LVGL component after the move. | The same `include_directories()` mechanism as today, pointed at the new directory. The firmware CI job catches a failure at once, with a missing-config `#error`. |
| `SimRacing::Protocol` is defined twice (root + exporter, or tests + exporter). | Every library add sits behind `if(NOT TARGET …)`: `simracing_add_lib()` and the exporter's own guard. |
| A test silently loses the frozen clock (e.g. a stub library that does not link `host_stubs`). | Today, all three stub builds link `host_stubs`. The `test_render_bindings*` assertions on cost counters fail loudly if the clock is live. |
| Out-of-tree consumers of `skin_engine_init()` break on the new parameter. | There are none. All four callers are in this repository and are updated in the same commit. |
| Untracked copies of the libraries in the working tree (`telemetry_exporter/{render_engine,skin_engine,telemetry,simulation}/`) are mistaken for the real ones. | They are not tracked and not built. Leave them out of the PR. |
