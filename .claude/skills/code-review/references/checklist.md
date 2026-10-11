# Review flag catalog

Sweep this after the first read-through, category by category. It is a prompt list, not a form:
skip categories the diff cannot touch, but say in "Checked and fine" which ones you did sweep.
Repo-specific facts behind several items are in [simracing-traps.md](simracing-traps.md).

---

## 1. Blast radius and side effects

- Who calls this function, from which task, on which core, holding which lock? Did the return
  value, error code, blocking behaviour or timing contract change?
- Even a `void` function changes behaviour through new early returns, new LVGL calls, new
  allocations, new blocking calls.
- Who else reads the fields being written? The render loop, the debug overlay, the stats logger,
  the simulation's main loop, the tests.
- Is there a near-duplicate path that needs the same change? Boot sequence vs skin switch
  (`app_main` vs `render_task` resync), firmware `fw/main/main.c` vs `simulation/src/main.c`,
  console command vs GUI command vs key/button binding in the exporter.
- Grep the key symbol across `libs/`, `fw/`, `simulation/`, `telemetry_exporter/`, `tests/`, `docs/`.
- Dead code left behind: unreferenced functions, stale `#include`s, a CMake target nobody links.
  Fine to keep for a stated reason; otherwise delete.
- Before changing a value, trace where it is set and the full range it can take (wire input is
  0..255 unless something bounds it).

### Removing a guard also removes what it accidentally gated

State in writing what could reach this code before the change versus after. Widening a parser's or
dispatcher's input surface IS the change under review.

### Input substitution: field A becomes field B

When a decision starts reading a different field or packet group, the risk is that B is **absent
or stale where A was present**: a packet type the exporter sends less often, a `*_valid` flag that
stays false until the first packet, a group only one provider (ACC vs iRacing) fills in. List the
producers of A and of B (`telemetry_packer`, each provider's `Poll()`) and diff them.

### When the change adds a guard or an invariant

1. Enumerate every writer of the protected state and give a per-writer verdict.
2. Enumerate what clears it. A flag nothing resets bricks the flow until reboot.
3. Check the guard's failure surface: is it logged, does the host learn anything, does anything
   get persisted before the guard rejects?

## 2. Concurrency, cores and locks

- Which tasks touch this state? Firmware: the UART task and the render task (and the LVGL port's
  own task), each pinned to a core in `app_main`. Simulation: the telemetry pthread and the main
  loop. Exporter GUI: the `SessionRunner` worker and the UI thread.
- Every access to `consumer_ctx_t` from outside the parser path goes through `ctx_mutex`. A new
  getter that reads `ctx.snapshot` without it is a torn-read bug on the board.
- Every LVGL call happens under the LVGL lock on the board. The render loop holds it around the
  command drain and the poll; anything called from elsewhere must take it (via the
  `skin_engine_lock_ops_t` it was given, not a direct `lvgl_port_lock` from `libs/`).
- Lock order: UI (LVGL) lock then `ctx_mutex`. Any new path that takes them the other way round, or
  calls into LVGL while holding `ctx_mutex`, can deadlock.
- Is anything slow done while holding the LVGL lock (SD reads, long loops, `vTaskDelay`)? The LVGL
  task cannot flush meanwhile. Deliberate in the skin commit; a bug almost anywhere else.
- `volatile` is not synchronization. A `bool` flag shared between tasks needs a lock, an atomic,
  or a documented single-writer argument.
- Exporter: no ImGui calls from the worker thread; the command queue and `SessionStatus` are the
  only crossing points.

## 3. Memory and resources

- Static allocation preferred. A new `malloc` on a per-frame or per-packet path is a finding.
- Where does it live? Large buffers belong in PSRAM; DMA and ISR-touched buffers need
  `heap_caps_malloc` with the right caps. Internal RAM is the scarce one.
- Stack: a new large local array in a task (`uart_rx`, `render`) or a deep recursion. Compare
  against the task's stack size constant; the firmware logs the high-water mark after a skin switch.
- Every allocation freed on every error path, including the rollback path of a skin commit.
- Fixed-size buffers fed from outside (wire args, `skin.json` strings, file paths): every copy
  bounded, every string terminated. `strncpy` without a terminator, `sprintf` without a size,
  `strlen` on wire bytes.
- Off-by-one on `NAME_MAX + 1` buffers and on `count` vs index.
- Exporter: RAII for handles (`HANDLE`, mapped views, COM port); no leak on the reconnect path.

## 4. Protocol and wire compatibility

- Any change to `libs/protocol/telemetry_protocol.h` changes both ends. Is the exporter's packer
  updated in the same change? Are the tests on both sides updated?
- Packed structs: field order and sizes are the wire format. Inserting a field shifts everything
  after it for any producer not rebuilt. Appending is the compatible direction; the consumer
  accepts `length >= sizeof(struct)`, so a longer payload from a newer exporter still decodes.
- Shrinking a struct or reordering fields is a breaking change. Say so explicitly, and say what an
  old exporter against a new firmware (and the reverse) will show.
- `TELEMETRY_MAX_PAYLOAD` bounds the parser buffer. Every payload struct, and command header plus
  args, must fit: the `_Static_assert`s in the header exist for this; a new struct needs one.
- Little-endian, `float` as IEEE-754 on both ends: true for ESP32-S3 and x86-64, worth a line if a
  new type (double, bitfield, `bool`, enum of unspecified size) appears in a wire struct.
- New packet type or opcode: added to the enum, to `is_known_command` (the switch has no default on
  purpose), to `dash_app_dispatch`, to the exporter's builders and console, to the tests, and to
  the docs that list them.
- System commands are sent 3x with one SEQ and deduped by (COMMAND, SEQ) over the last
  `TELEM_CMD_DEDUPE_HISTORY` accepted. Is the new command idempotent if a repeat leaks through? Is
  it relative (needs dedupe) or absolute (survives re-application)?
- Parser state machine: after any error, does it return to `STATE_WAIT_START_1`? Can any input
  leave it stuck, or index past `payload[]`?

## 5. LVGL, rendering and the panel

- LVGL calls only on the UI thread under the lock, never from the UART task.
- The render engine only re-renders when the formatted text changes. A new formatter must be
  deterministic for the same input, or it re-renders every poll. A new binding target that is not
  a label needs its own `update_cb`.
- Bindings on non-active screens are skipped during poll. After anything that changes the active
  screen or rebuilds widgets, is there a `render_engine_refresh_all` so they do not show stale or
  static text?
- Formatter output fits the binding cache and the `tmp` buffer; truncation is silent.
- Work per poll: the render loop runs every 30 ms. A new O(bindings x something) scan, a string
  format in a hot loop, or an extra `lv_obj_invalidate` competes with the RGB DMA for PSRAM.
- Anything that rebuilds the screen on the board needs the backlight-off / settle / restart /
  backlight-restore sequence, or it tears (see traps: PSRAM contention).

## 6. Skin engine and the SD card

- Stage (no LVGL, parse and validate) then commit (under the lock). New validation belongs in
  stage, so a bad skin never touches the screen.
- Commit failure rolls back; rollback failure shows the built-in error screen. Does the change keep
  every exit of commit on one of those three outcomes?
- Skin names come off the wire: they go through `skin_catalog` validation before touching a path.
  A new path built from external input that skips it is a traversal bug.
- `.active` is written only after a successful switch, tmp + rename. A new persisted file should
  follow the same pattern.
- Every `skin.json` under `simulation/assets/` still parses after a parser change. Unknown keys:
  ignored or rejected, and is that consistent with existing skins?
- SD reads after the panel is running contend with the RGB DMA. A new SD access outside boot or the
  commit window is a tearing risk.

## 7. Build systems and CMake

- **Dual build.** `libs/*/CMakeLists.txt` branch on `IDF_PATH`. A new source, include dir, or
  dependency must be added to the `idf_component_register` branch (`SRCS`, `INCLUDE_DIRS`,
  `REQUIRES` / `PRIV_REQUIRES`) **and** the desktop branch. Asymmetry builds green on host tests and
  fails `idf.py build`, or the reverse.
- `libs/` itself must not gain a `CMakeLists.txt` (ESP-IDF would treat it as one component).
- Desktop: the LVGL-free core target (`render_engine_core`, `skin_engine_core`) must stay LVGL-free;
  an LVGL include added to a core source breaks host tests.
- Tests link the libraries' targets and use `render_engine_add_library()`,
  `dash_app_add_library()`, `iracing_provider_add_library()` for stub builds. `tests/` should not
  list component sources. A new source in a library reaches the tests without touching
  `tests/CMakeLists.txt`.
- New FetchContent dependency: declared once in `cmake/Dependencies.cmake`, pinned to a tag. LVGL
  version must match `fw/dependencies.lock`.
- Build configurations: `RENDER_ENGINE_DEBUG`, `ASAN`, `WARNINGS_AS_ERRORS`. Code behind a debug
  flag is compiled by nothing in the default presets; check it still builds.
- Renamed or moved files: old path gone from every CMake file, `cmake/*.cmake`, `ci.yaml`,
  `Makefile`, `simracing-dash.code-workspace`, `CLAUDE.md` files and READMEs.
- Kconfig: a new `CONFIG_*` has a `Kconfig` entry, a value in `fw/sdkconfig.defaults` if non-default,
  and a desktop default (the desktop has no sdkconfig).

## 8. Error handling and platform conventions

- Every ESP-IDF call checked: `ESP_ERROR_CHECK()` where failure is fatal at boot, explicit
  `esp_err_t` handling where it is recoverable at runtime. `ESP_ERROR_CHECK` on a runtime path the
  host can trigger (a bad skin, a missing file) is a reboot loop waiting to happen.
- `ESP_LOGx(TAG, ...)` with a static `TAG` per file, never `printf` in firmware or `libs/`.
- Tasks created with `xTaskCreatePinnedToCore`, return value checked. Delays with
  `vTaskDelay(pdMS_TO_TICKS(ms))`, never busy-waits.
- Desktop shims (`esp_compat`) must not change semantics silently: a desktop arm that returns
  success where the board would fail hides the bug from every host test.
- Values that are legal but unmapped: gear beyond the gear count, negative position, zero total
  laps, NaN or infinite floats from a game, empty track name, a skin with zero screens.

## 9. Exporter specifics

- Portable libraries stay free of `<windows.h>`: they are built and tested on Linux CI.
- `main.cpp` stays a thin CLI; behaviour belongs in `ExporterSession` so the CLI and GUI agree.
- `ExporterSession::Send()` is the single path for dash commands (3x, one seq, also recorded). A
  new command path that bypasses it loses dedupe and recording.
- Serial loss: writes time out, the port goes `kLost` and is reopened about once a second. A new
  blocking call on the tick path can freeze the GUI.
- Providers: `Connect()` / `Poll()` handle the game exiting mid-session, torn reads (iRacing's
  rotating buffers), and car-dependent variables.
- Config file: loading never fails, bad fields fall back with a warning, saving is tmp + rename. A
  new field follows that.
- Google C++ style per `.clang-format`; C++20.

## 10. Tests

- Is there a test for the exact edge case being fixed, not only the happy path?
- Does a stub hide the failure? `tests/stubs/lvgl.h` and the fake engines do nothing by default; a
  bug that lives in the real LVGL call is invisible to host tests. `test_skin_switch` (sim-test) is
  the one test with real LVGL.
- `ESP_COMPAT_FROZEN_CLOCK` freezes time at 0 in `tests/`: time-dependent logic is not exercised
  unless the test drives it.
- Was each behavioural change seen red (revert the fix, watch a test fail)?
- Firmware-only code (`fw/`, `#ifdef ESP_PLATFORM` arms) has no host test. Say what was read
  instead.
- Count against a baseline: a failure or warning that also exists on `main` is not this change's.

## 11. Documentation and comments

- Comments that assert behaviour the code does not have are findings, including ones the change
  made wrong by changing a fact they relied on (core assignment, delay rationale, queue depth).
- `CLAUDE.md`, `telemetry_exporter/CLAUDE.md`, READMEs and `docs/` updated when the change moves
  files, adds opcodes, changes the data flow or build commands.
- A constant whose comment justifies it with the wrong constraint is a finding even when the value
  is right.
- A `file.c:NNN` reference inside a shipped comment rots; name the file and the symbol.

## 12. Scope and process

- Walk the issue's acceptance criteria: met, partial, not met, unverifiable.
- Out-of-scope changes bundled into the PR, especially work the issue explicitly deferred.
- Product decisions (what a screen shows, which game is supported) are not the reviewer's call:
  write a short either/or question the author can take to whoever decides.
- Commit subject: conventional style with a scope, as in history (`fix(render_engine): ...`,
  `refactor(exporter): ...`); PR title carries the issue number.

---

## Questions worth pre-answering

- "Does this still build with `idf.py`?" (dual CMake, Kconfig, ESP-only includes)
- "Does the simulation need the same change?"
- "Does the exporter need the same change?" (protocol, commands)
- "What happens if this command arrives twice / three times / while a skin switch is running?"
- "What happens on garbage or truncated input?"
- "Which core runs this, and what else is on that core?"
- "Does this hold the LVGL lock for long?"
- "Will this tear the panel?"
