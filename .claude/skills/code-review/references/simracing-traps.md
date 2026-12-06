# simracing_dash confirmed traps

Repo-specific failure modes, each verified against the code when this file was written
(2026-10-11). Code moves: re-read the cited symbol before relying on an entry, and update or delete
the entry if it no longer holds. Check the ones the diff touches.

## Cores, tasks and locks

**The core assignment in `CLAUDE.md` is stale.** The root `CLAUDE.md` data-flow diagram says
"UART (Core 0) ... render_engine (Core 1)". In `app_main` (`fw/main/main.c`) the `uart_rx` task is
pinned to core 1, next to the LVGL task, and the render task goes to `RENDER_TASK_CORE`, commented
as core 0. The reason is in the comment above the `uart_task` creation: the RGB panel's
bounce-buffer refill ISR is registered on core 0 (where `app_main` runs) and has a hard deadline.
Any claim about "which core" comes from `xTaskCreatePinnedToCore`, never from the doc. A change that
moves work onto core 0 has to answer to that ISR.

**The render loop holds the LVGL lock across the whole command drain and the poll.** In
`render_task`: `lvgl_port_lock(-1)`, `while (telemetry_consumer_take_command) dash_app_dispatch`,
`render_engine_poll_telemetry`, `lvgl_port_unlock`. So everything `dash_app_dispatch` reaches
(including a full skin commit with SD reads) runs with the LVGL task blocked. That is deliberate
for the commit (see `hook_before_commit`'s comment). It also means a slow new opcode freezes the
display for its whole duration.

**The LVGL port lock is recursive** (`xSemaphoreCreateRecursiveMutex` in
`fw/components/lvgl_port/lvgl_port.c`). `skin_engine` functions that take the injected lock can be
called from inside the render loop's critical section without deadlocking. Do not report that as a
self-deadlock. The simulation passes `NULL` lock ops to `skin_engine_init` (single UI thread).

**Lock order is LVGL lock, then `ctx_mutex`.** Stated in `telemetry_consumer_take_command`. The
parser task takes only `ctx_mutex` and never touches LVGL. Any new code that calls LVGL (or a hook
that does) while holding `ctx_mutex` breaks that argument.

**`telemetry_consumer_get_tyres` does not take `ctx_mutex`**, unlike every other getter in
`libs/telemetry/telemetry_consumer.c`. A tyre packet decoded on the UART task while the render task
copies can tear. Pre-existing; if a diff touches tyres or copies this getter as a template, flag it.

**`telemetry_consumer_get_snapshot` returns a raw pointer** to the shared snapshot with a warning
comment. The simulation's stats logging reads counters through it unlocked. Fine for stats; a new
caller that makes a decision from it is a finding.

**`hook_set_backlight` defers to the resync.** While `resync_pending` is set, the render loop owns
the backlight and restores `app.backlight_on` after `waveshare_rgb_lcd_restart`. A new path that
switches the backlight directly can expose a not-yet-resynced, torn panel.

## PSRAM, SD and the RGB panel

**SD reads into PSRAM while the RGB DMA streams from PSRAM cause tearing and boot failures.**
Root-caused in `docs/investigations/lcd-boot-investigation.md` (PSRAM bandwidth is shared between EDMA and CPU)
and fixed across PRs #25 and #44. The mitigations that must stay intact:

- Boot does all SD I/O (catalog, `skin_engine_load_assets`) **before** `waveshare_esp32_s3_rgb_lcd_init`.
- The UI is built with the LVGL lock held so the LVGL task flushes nothing meanwhile.
- After release: 200 ms settle (2+ frames), `waveshare_rgb_lcd_restart()`, then backlight on.
- A skin switch mirrors this: `before_commit` blanks the backlight, the render loop does the settle
  and restart after unlocking.

Any new SD access while the panel runs, any reordering of boot steps, or any new screen rebuild
without the resync is a tearing risk that host tests and the simulation cannot show.

**`CONFIG_LCD_RGB_RESTART_IN_VSYNC` must stay off** (`fw/sdkconfig.defaults`, found on the board
2026-12-06, #124). With it on, esp_lcd v5.5.3 restarts the DMA at bounce buffer 0 every VSYNC but
never resets `bb_eof_count`, whose parity picks the bounce buffer each EOF refills, and it ignores
`need_restart`, so `waveshare_rgb_lcd_restart()` does nothing. Any flash write while the panel
streams (OTA update, the self-test's otadata write) holds the non-IRAM GDMA ISR off and loses EOF
interrupts; an odd number lost leaves the panel torn (bands, jitter, displaced chunks) until a
reboot, and no resync fixes it. A skin switch never showed it because SD reads do not mask ISRs.
A diff that turns it back on, or a local `fw/sdkconfig` that still has it (`idf.py` keeps an
existing value over the defaults), is a finding, unless the IDF it builds with has the upstream fix
(espressif/esp-idf#19070, commit 7227d74bf7: v6.1.1, and `release/v5.5` after v5.5.6).

**Poll period vs frame time.** The render loop sleeps 30 ms; the comment explains it was chosen
against a ~33.7 Hz panel and kept at the current 20 MHz pixel clock (~46 ms per frame). Polling
faster only costs PSRAM bandwidth. A change to the pixel clock in `rgb_lcd_port.h` should revisit
that comment.

**UART buffer headroom.** `uart_task` delays 5 ms per loop; at 115200 baud ~58 bytes arrive per
period against a 512-byte driver buffer. A slower UART loop (more work per byte, a longer delay)
eats that margin; check the arithmetic.

## Protocol and the command path

**`TELEMETRY_MAX_PAYLOAD` is 64**, not the 240 the header's ASCII diagram still shows. The define
and its comment are what the parser enforces (`STATE_WAIT_LENGTH` rejects anything larger). The
diagram is stale.

**Payload decode accepts `length >= sizeof(struct)`** and copies exactly `sizeof(struct)`. Longer
payloads from a newer exporter decode (forward compatible). Shorter ones are counted as received
and silently not applied: the `*_valid` flag stays as it was and nothing bumps `packets_errors`.
A reordered or shrunk struct therefore shows as "dash stopped updating that group", not as errors.
Session and electronics (since #107) and powertrain (since #110) are the exception:
`copy_payload()` accepts them down to `TELEM_SESSION_MIN_PAYLOAD` / `TELEM_ELECTRONICS_MIN_PAYLOAD`
/ `TELEM_POWERTRAIN_MIN_PAYLOAD` (their layout before the appended field) and zeroes the fields a
shorter payload lacks, except powertrain's `fuel_used`, which reads `TELEM_FLOAT_NONE` because 0
is a reading for it. The static asserts at the end of `telemetry_protocol.h` pin the three
layouts: a field inserted mid-struct there fails the build, and a new field must go at the end.
Tyres and session ID still need the full struct; either one that grows needs the same treatment,
or old exporters and `.trec` files freeze that group.

**Unknown opcodes are queued, counted (`commands_unknown`) and ignored by `dash_app_dispatch`'s
default.** That is the forward-compatibility promise; a change that rejects them in the consumer
breaks a newer exporter against older firmware.

**`is_known_command` has no `default` on purpose**, so `-Wswitch` flags a new `system_cmd_ops_t`
value. A diff that adds a `default:` there silently removes that check.

**A full command queue drops the newest and does not record it as seen**, so the host's next
retransmit can still land (comment in `enqueue_command`). A change that records dropped commands
in the dedupe history turns a transient overflow into permanent loss. Queue depth 8, dedupe
history 4 (`telemetry_consumer.h`).

**Dedupe history is 4 accepted (COMMAND, SEQ) pairs.** The exporter sends every command 3x with
one seq, starting from a random seq. More than 4 distinct commands interleaved inside a repeat
window could let a repeat through; relative commands (`CYCLE_SCREEN`) are the ones that would
over-shoot.

**`SET_SKIN` args are wire bytes joined onto a path.** `skin_catalog_name_from_args` and
`skin_catalog_name_valid` are the only thing turning away `../x` and `a/b`. Every new path built from
command args goes through them.

## Skin switching and persistence

**`.active` write is tmp, unlink old, rename** (`skin_catalog_write_active`). A power cut between
unlink and rename leaves no `.active`; boot then falls back to `CONFIG_SKIN_ENGINE_DEFAULT_SKIN`,
then the first skin found. Accepted behaviour, not a finding, unless a change removes the fallback.

**`.active` is written before `after_commit`**, so on the firmware the SD write happens with the
backlight still off. Reordering `commit_skin_switch` exposes the write's glitch.

**`render_engine_refresh_all` after every commit.** The poll only forwards groups whose dirty bit is
set, so without it rare groups (session_id) stay at their static text until their next packet. Any
new path that rebuilds widgets needs the same.

**`skin_dir` is seeded even when the boot load fails**, so `RELOAD_SKIN` from the error screen
retries the same skin. A change that clears it on failure removes that recovery path.

## Dual build and CMake

**Debug configurations are not built by the default presets.** PR #71 fixed `RENDER_ENGINE_DEBUG`
builds that failed on a missing `esp_timer` include and CMake requirement, unnoticed because no
default build compiles that code. Any change inside `#if RENDER_ENGINE_DEBUG` (or touching
`render_debug.c`) needs `-DRENDER_ENGINE_DEBUG=ON` built, or a "Not verified" line.

**`idf.py` is not available on this machine; CI's `Firmware` job (container
`espressif/idf:v5.5.3`) is the only firmware build.** It builds with IDF's `-Werror=all`, while host
CI currently runs `WARNINGS_AS_ERRORS: OFF`. A warning that is harmless on host is a firmware
build break.

**The firmware component list comes from `EXTRA_COMPONENT_DIRS`** pointing at `libs/` in
`fw/CMakeLists.txt`. A new library directory under `libs/` becomes a component automatically; it
still needs its own dual-mode `CMakeLists.txt` and must be `REQUIRES`-ed by whoever uses it.

**FetchContent pins live in `cmake/Dependencies.cmake`;** the LVGL tag there must match the LVGL
entry in `fw/dependencies.lock`. A bump on one side only means the simulation and the board run
different LVGL.

**Moves are frequent in this repo** (`fw/components` to `libs/` in #75, exporter reorganisations in
#70). After any move, grep the old path in `CMakeLists.txt` files, `cmake/`, `.github/workflows/ci.yaml`,
`Makefile`, `simracing-dash.code-workspace`, and every `CLAUDE.md` / README.

## Exporter

**Windows-only apps, portable libraries.** The CLI and GUI build only on Windows (MinGW, static
SDL2 from vcpkg); the portable libraries build and are tested on Linux CI. A `<windows.h>` include
in a portable library breaks host tests on Linux; `iracing_provider` gets a stub `windows.h`
through `iracing_provider_add_library()`.

**The GUI target is skipped with only a configure warning when SDL2 is missing.** CI names both
targets explicitly so that becomes a failure. A local exporter build "passing" without SDL2 did not
build the GUI.

**`telemetry_exporter/CLAUDE.md` paths may lag the code** (the current branch renames `core/` to
`common/` and `telemetry_provider/` to `pipeline/`). Verify paths against the tree.

## Operational notes for the reviewer

- `gh` is not installed and the repo is private: use this skill's `gh.sh` (token from
  `git credential fill`). Never print the token.
- Toolchain on this machine: MSYS2 UCRT64 (`/c/msys64/ucrt64/bin` first on `PATH`,
  `SDL2_DIR=C:/msys64/ucrt64/lib/cmake/SDL2`). The `C:\mingw32` GCC 7.3 on the default `PATH` is too
  old for the exporter's C++20.
- `sim-test-asan` needs libasan; it runs in CI (Linux), not with this MinGW toolchain.
- Hardware behaviour (tearing, touch, SD timing, backlight) can only be verified on the device;
  `docs/guides/e2e-test-plan.md` lists the manual checks.
