# Dynamic Skin Switching — Technical Specification

| | |
|---|---|
| Status | Draft |
| Implements | [FUNCTIONAL_SPEC.md](FUNCTIONAL_SPEC.md) (FR-x / NFR-x references below point there) |
| Components | `skin_engine`, `render_engine`, `fw/main`, `simulation`, `telemetry_exporter` |
| Protocol impact | **None.** `SYS_CMD_SET_SKIN (0x03)` and `SYS_CMD_RELOAD_SKIN (0x04)` are already on the wire (#46). |

---

## 1. Current state

| Piece | Where | State |
|---|---|---|
| Wire opcodes | `fw/components/telemetry/telemetry_protocol.h:129-130` | Done. `SET_SKIN` args are `char[1..32]`, either NUL-padded or exact length (both round-trip, see `tests/exporter/test_telemetry_packer.cpp:124-160`). |
| Queue and dedupe | `telemetry_consumer.c` | Done. 8-deep FIFO, `(cmd, seq)` dedupe, drained by the UI thread. |
| Teardown | `skin_engine_unload()` `skin_engine.c:54` | Done and safe (#48): bindings → widgets → assets. Needs the LVGL lock. |
| Parse + asset load | `skin_engine_load_assets()` `skin_engine.c:147` | Parse and asset loading are **fused** in one function. There is no way to validate a skin without loading it. |
| Build | `skin_engine_build_ui()` `skin_engine.c:243` | Done. On failure it unloads. |
| Dispatch | `fw/main/main.c:204`, `simulation/src/main.c:86` | Logs "not supported yet". |
| Boot skin | `fw/main/main.c:304` | Hardcoded `"/sdcard/skins/test_skin"`. |
| Fallback | `engine->fallback_active` | Field exists, never set. There is no error screen. |
| Render refresh | `render_engine_poll_telemetry()` | Driven by dirty bits only. After a rebuild, groups that are not dirty (e.g. `session_id`) stay blank until their next packet. |

Relevant platform facts:

- **Firmware task layout.** `app_main` runs on **Core 0** and runs the render
  loop and dispatch. The LVGL task is pinned to **Core 1**, priority 2. The UART
  parser runs on Core 1.
- **Locking.** The render loop holds `lvgl_port_lock` around drain + poll.
  Dispatch runs with the lock held.
- **PSRAM.** `CONFIG_SPIRAM_USE_MALLOC=y` with `ALWAYSINTERNAL=16384`, so any
  `malloc` of 16 KB or more lands in PSRAM, `skin_desc_t` (~63 KB) included.
  Framebuffers: 2–3 × 1.2 MB.
- **Contention.** SD reads while the RGB DMA streams from PSRAM cause desync or
  tearing (`docs/lcd-boot-investigation.md`). Boot avoids this by loading assets
  **before** LCD init, then doing backlight-off → 200 ms → `waveshare_rgb_lcd_restart()`
  → backlight-on.
- **Active-screen deletion.** Deleting LVGL's active screen sets `disp->act_scr = NULL`
  with a warning (`lv_obj_tree.c:85`). Always load another screen before
  unloading.

## 2. Design overview

```mermaid
sequenceDiagram
    participant UART as uart_task (Core 1)
    participant Q as cmd FIFO
    participant Loop as render loop (Core 0, holds LVGL lock)
    participant SE as skin_engine
    participant SD as SD card
    participant LCD as backlight / RGB panel

    UART->>Q: SET_SKIN "dark" (seq n)
    Loop->>Q: take_command()
    Loop->>Loop: skin_catalog_name_from_args() + resolve()
    Loop->>SE: skin_engine_stage(dir)  [no LVGL]
    SE->>SD: read + parse skin.json
    alt invalid (FR-4)
        SE-->>Loop: error → log, nothing touched
    else valid
        Loop->>LCD: backlight off (if on)
        Loop->>SE: skin_engine_commit(staged)
        SE->>SE: load placeholder screen, unload old
        SE->>SD: load assets (PSRAM)
        SE->>SE: build UI, show screen 0
        alt failure
            SE->>SD: reload previous skin (rollback)
            SE->>SE: or show error screen
        end
        SE-->>Loop: result
        Loop->>Loop: render_engine_refresh_all()
        Loop->>SD: persist name (only if OK, FR-14)
        Loop->>Loop: resync_pending = true
    end
    Loop->>Loop: drain remaining cmds (FR-8), poll, unlock
    Loop->>LCD: [if resync_pending] 200 ms → lcd_restart → restore backlight
```

Key points:

1. **Two-phase API: `stage` then `commit`.** Staging reads and parses the JSON
   with no LVGL and no side effects. Only a valid staged skin reaches `commit`.
   This gives FR-4 for free. It also lets the firmware turn the backlight off
   *only* when a teardown is really coming (no flicker on a typo).
2. **The switch runs synchronously inside the drain loop**, with the LVGL lock
   held throughout. Later commands in the FIFO therefore see the new skin
   (FR-8). Holding the lock is deliberate:
   - the LVGL task does no flushes, so the CPU generates no extra PSRAM traffic
     while the SD DMA is busy;
   - the frozen frame is invisible anyway, because the backlight is off.
3. **LCD resync happens after unlock**, mirroring the boot sequence. It runs
   once per loop iteration no matter how many switches were drained.

## 3. Component changes

### 3.1 New module: `skin_catalog` (pure C, host-testable)

`fw/components/skin_engine/include/skin_catalog.h` and `src/skin_catalog.c`.
It has no LVGL and no FreeRTOS: it only uses stdio, dirent and stat, with
`esp_compat.h` on the host. It must be added to `idf_component_register`, to
`cmake/SharedLibraries.cmake` and to `tests/CMakeLists.txt` (`skin_engine_core`).

```c
#define SKIN_CATALOG_NAME_MAX 32            /* matches the wire arg width */
#define SKIN_CATALOG_ACTIVE_FILE ".active"  /* <root>/.active holds "<name>\n" */

/* FR-3. Rejects: empty, >32 chars, '.'-prefixed, '/', '\\', control chars,
 * anything outside [A-Za-z0-9 _.-], a leading/trailing space, a trailing '.'
 * (FAT strips the last two). */
bool skin_catalog_name_valid(const char *name);

/* stat("<root>/<name>/skin.json") is a regular file. False for invalid names. */
bool skin_catalog_exists(const char *root, const char *name);

/* Decodes a SET_SKIN arg: length = strnlen(args, arg_len), so NUL-padded and
 * exact-length both work. Rejects arg_len == 0, a leading NUL, length > 32,
 * and an invalid name. */
esp_err_t skin_catalog_name_from_args(const uint8_t *args, uint8_t arg_len,
                                      char out[SKIN_CATALOG_NAME_MAX + 1]);

/* "<root>/<name>". ESP_ERR_INVALID_SIZE if it would truncate: out_len is
 * sizeof(engine->skin_dir) == 128, and the snprintf return value is checked. */
esp_err_t skin_catalog_resolve(const char *root, const char *name, char *out, size_t out_len);

/* Persistence (FR-13/14). read_active: missing file → ESP_ERR_NOT_FOUND; the
 * contents are trimmed and re-validated. write_active: writes .active.tmp,
 * unlink(.active), rename(). FatFS rename() fails when the target exists,
 * hence the unlink. */
esp_err_t skin_catalog_read_active(const char *root, char out[SKIN_CATALOG_NAME_MAX + 1]);
esp_err_t skin_catalog_write_active(const char *root, const char *name);

/* FR-13 boot order: .active → preferred_default → first dir (alphabetical)
 * containing skin.json. Every candidate is checked with stat(<dir>/skin.json).
 * ESP_ERR_NOT_FOUND if nothing qualifies. */
esp_err_t skin_catalog_select_boot(const char *root, const char *preferred_default,
                                   char out[SKIN_CATALOG_NAME_MAX + 1]);
```

**Why a separate module:**
- Name and path handling is the security boundary for wire input (S6).
- It needs to be unit-tested without LVGL.
- Both mains need it identically.

### 3.2 `skin_engine`

**Struct additions** (`skin_engine.h`):

```c
typedef struct {
    /* ...existing fields... */
    lv_obj_t *placeholder;        /* persistent built-in screen; never in screens[] */
    lv_obj_t *placeholder_label;  /* error text; hidden during a normal switch */
} skin_engine_t;

typedef struct {
    char dir[128];                /* same width as skin_engine_t.skin_dir */
    skin_desc_t *desc;            /* heap (PSRAM via malloc); owned until commit/discard */
} skin_staged_t;

typedef enum {
    SKIN_SWITCH_OK,
    SKIN_SWITCH_NOOP,         /* same dir, loaded, not in fallback (FR-7) */
    SKIN_SWITCH_REJECTED,     /* stage failed; nothing touched (FR-4) — only from switch()/reload() */
    SKIN_SWITCH_ROLLED_BACK,  /* new skin failed, previous one restored (FR-5) */
    SKIN_SWITCH_FAILED,       /* error screen is up, fallback_active = true (FR-6) */
} skin_switch_result_t;
```

**Error propagation.** `engine_ensure_asset()` returns the real
`skin_asset_load()` error instead of `-1`, or `ESP_ERR_NO_MEM` when the
registry is full. This lets the error screen say *why* a skin failed: missing
file, corrupt asset, size, or memory.

**Refactor, no behaviour change.** Split `skin_engine_load_assets()` into two
static helpers. The public `skin_engine_load_assets()` becomes
`parse` + `load_assets_from_desc`, so the boot path is unchanged.

- `static esp_err_t parse_skin_json(const char *dir, skin_desc_t **out)` — the
  stat, fopen, read and `skin_json_parse` part of today's `skin_engine_load_assets()`.
- `static esp_err_t load_assets_from_desc(skin_engine_t *, skin_desc_t *)` — the
  asset scan loop plus the existing rollback, which calls `release_assets()` only.

**New public API:**

```c
/* Phase 1 — no LVGL, no lock, no side effects on the engine. */
esp_err_t skin_engine_stage(const char *skin_dir, skin_staged_t *out);
void      skin_staged_discard(skin_staged_t *staged);

/* Phase 2 — caller holds the LVGL lock. Always consumes `staged`.
 * `force` = true for RELOAD (bypasses the NOOP check). */
skin_switch_result_t skin_engine_commit(skin_engine_t *engine, skin_staged_t *staged, bool force);

/* Convenience: stage + commit, for callers with nothing to do in between
 * (simulation). A stage failure returns SKIN_SWITCH_REJECTED and reports the
 * cause through *stage_err (may be NULL). */
skin_switch_result_t skin_engine_switch(skin_engine_t *engine, const char *skin_dir, esp_err_t *stage_err);
skin_switch_result_t skin_engine_reload(skin_engine_t *engine, esp_err_t *stage_err);

/* Show the built-in error screen with a message; sets fallback_active.
 * Caller holds the LVGL lock. Also used at boot (no SD / no skin). */
void skin_engine_show_error(skin_engine_t *engine, const char *msg);
```

**`skin_engine_commit()` algorithm:**

```
1. if !force && loaded && !fallback_active && strcmp(staged->dir, skin_dir) == 0:
       discard staged; return NOOP
2. char prev_dir[128] = skin_dir; bool had_skin = loaded && !fallback_active
3. ensure_placeholder(); hide label; lv_screen_load(placeholder)
       // the active screen must not be one we are about to delete
4. skin_engine_unload(engine)                  // #48 order; resets bindings, frees assets
5. skin_dir = staged->dir
   err = load_assets_from_desc(engine, staged->desc)  // on success engine->desc = staged->desc
   if err == OK: err = skin_engine_build_ui(engine)    // shows screen 0, frees desc
   staged->desc = NULL                          // ownership moved or freed either way
   if err == OK: return OK
6. log failure; skin_engine_unload(engine)     // clean the partial state
   if had_skin && strcmp(prev_dir, skin_dir) != 0:
       skin_dir = prev_dir
       if skin_engine_load_assets(engine) == OK && skin_engine_build_ui(engine) == OK:
           return ROLLED_BACK
       skin_engine_unload(engine)
7. skin_engine_show_error(engine, "Skin '<basename>' failed: <reason>")
   return FAILED
```

Notes on the algorithm:

- **Reload of a skin whose assets are now broken.** `prev_dir == skin_dir`, so
  there is no rollback and the result is the error screen. A broken JSON is
  still caught at stage time, so the current skin stays up.
- **Placeholder screen.** It is created lazily with `lv_obj_create(NULL)`: a
  black background plus one label in `LV_FONT_DEFAULT` (built-in, needs no SD).
  It lives for the life of the engine. It is **never** added to `screens[]`, so
  `skin_engine_unload()` never deletes it.
- **`fallback_active`.**
  - Set by `skin_engine_show_error()`.
  - Cleared by `skin_engine_unload()`, which already does this.
  - The `skin_engine_unload()` comment that calls fallback "not-yet-implemented"
    gets updated.
- **Screen navigation while the error screen is up.** `screen_count == 0`, so
  `SET_SCREEN` and `CYCLE_SCREEN` warn and do nothing. Dispatch already
  handles this.

### 3.3 `render_engine`: `render_engine_refresh_all()` (FR-9)

```c
/* Re-apply every group whose snapshot is valid, regardless of dirty bits.
 * Call after (re)building bindings. Does not consume dirty bits. */
int render_engine_refresh_all(render_engine_t *engine);
```

Implementation: factor the body of `render_engine_poll_telemetry()` into
`static int apply_groups(engine, uint32_t mask)`.

- `poll_telemetry` calls `apply_groups(engine, take_dirty())`.
- `refresh_all` calls `apply_groups(engine, DIRTY_ALL)`.

The per-group getters already return `false` for groups that are not yet valid.
The new bindings start with an empty `cache`, so every widget is written once.

> Side note, out of scope: `SET_SCREEN` has the same staleness for rare groups,
> because bindings on inactive screens are skipped (#42). Calling
> `refresh_all()` after `skin_engine_show_screen()` would fix it. It is worth a
> follow-up issue and is not part of this work.

### 3.4 Firmware: `fw/main/main.c`

- **Kconfig** (new `fw/components/skin_engine/Kconfig`):
  - `SKIN_ENGINE_ROOT` (string, default `"/sdcard/skins"`)
  - `SKIN_ENGINE_DEFAULT_SKIN` (string, default `"test_skin"`)
- **Dispatch context.** Replace the `skin_engine_t *` parameter with:

  ```c
  typedef struct {
      skin_engine_t   *skin;
      render_engine_t *render;
      bool backlight_on;     /* tracked; SET_BACKLIGHT updates it (FR-11) */
      bool resync_pending;   /* set by a committed switch; consumed after unlock */
  } dash_ctx_t;
  ```

- **`SET_SKIN`:**
  1. `name_from_args`, then `resolve(CONFIG_SKIN_ENGINE_ROOT, ...)`, then
     `skin_engine_stage`. Any failure → `ESP_LOGW` and return.
  2. Backlight off if on.
  3. `commit(force=false)`.
  4. If the result is `NOOP`: restore the backlight immediately. There is no
     resync.
  5. Otherwise:
     - call `render_engine_refresh_all()`;
     - if `OK`, call `skin_catalog_write_active()`, while the backlight is still
       off;
     - set `resync_pending = true`;
     - log the result, duration (`esp_timer_get_time`) and
       `heap_caps_get_free_size(MALLOC_CAP_SPIRAM / MALLOC_CAP_INTERNAL)` before
       and after (FR-18).
- **`RELOAD_SKIN`:** the same, with `stage(skin->skin_dir)` and `force=true`.
  It never persists.
- **Render loop.** After `lvgl_port_unlock()`, if `ctx.resync_pending`:
  1. `vTaskDelay(pdMS_TO_TICKS(200))`
  2. `waveshare_rgb_lcd_restart()`
  3. backlight on only if `ctx.backlight_on`
  4. clear the flag
- **Boot:**
  1. `skin_catalog_select_boot(ROOT, DEFAULT, name)` runs before LCD init (SD
     I/O stays in the safe window).
  2. `skin_catalog_resolve`, then `skin_engine_init(&skin, &render, dir)`.
  3. If there is no SD card, no skin was found, or the load or build fails,
     call `skin_engine_show_error()` under the lock after `lvgl_port_init()`,
     instead of today's log-and-blank.
  4. Remove the hardcoded path.

### 3.5 Simulation: `simulation/src/main.c`

- **CLI:**
  - `--skins-root <dir>` sets the root.
  - Otherwise, when `--skin <dir>` is given: root = `dirname(dir)`, boot = that
    dir, and `.active` is ignored for boot.
  - Otherwise: root `./assets`, boot via `skin_catalog_select_boot(root, "test_skin")`.
- **Dispatch.** It mirrors the firmware minus backlight and resync.
  `skin_engine_switch()` / `skin_engine_reload()` are enough here: there is no
  lock (single thread) and nothing to do between the two phases. Call
  `render_engine_refresh_all()`, then persist on OK.
- **"Next >" button.** Today it is created only when `screen_count > 1` at
  startup. Create it always: dispatch already guards counts. The other option,
  toggling `LV_OBJ_FLAG_HIDDEN` after each switch, costs more code for a dev
  button.
- **F5 hotkey (FR-16).**
  1. Register an SDL event watch (`SDL_AddEventWatch`) that sets a
     `static volatile bool reload_requested` on `SDL_KEYDOWN` + `SDLK_F5`.
  2. The main loop turns it into a local `RELOAD_SKIN` `telemetry_command_t`
     and runs it through `dispatch_system_command()`, the same pattern as
     `next_screen_cb`.

  The watch runs inside `SDL_PumpEvents`, which LVGL's SDL driver calls on the
  main thread, so the flag has no cross-thread race. Just keep it tiny.
- **Git.** Add `simulation/assets/.active` to `.gitignore`.

### 3.6 Exporter: stdin console (FR-17)

- **`ConsoleCommands` class** (`telemetry_exporter/console/console_commands.{h,cpp}`):
  - A `std::thread` loops on `std::getline(std::cin, line)`.
  - It parses:
    - `skin <name>` → `SET_SKIN`; the name is checked for ≤ 32 bytes, and the
      dash does the real validation;
    - `reload` → `RELOAD_SKIN`;
    - `screen <n>` → `SET_SCREEN`;
    - `next` / `prev` → `CYCLE_SCREEN ±1`;
    - `help`.
  - Parsed commands are pushed into a mutex-guarded `std::deque<PendingCommand>`.
- **Sending.** The main loop drains the deque **on the main thread** before
  `telemetry.Tick()`, so serial writes never interleave with telemetry frames.
  For each command:
  1. `BuildSystemCommandPacket(cmd, seq++, ...)`;
  2. `serial->write()` × 3 (the repeat half of repeat-and-dedupe, #46);
  3. `recorder->...` if recording, so replays reproduce the switch.

  The parser is a pure function `ParseConsoleLine(std::string_view) -> ConsoleLine`
  so it can be unit-tested in `tests/exporter/`. `ConsoleLine` tells apart an
  empty line, `help`, a command and an error with its reason; an
  `optional<PendingCommand>` could not, and the reader thread prints the reason.
- **Seq.** It starts at a random value (`std::random_device`), because the dash
  remembers recent (COMMAND, SEQ) pairs across an exporter restart.
  The parser is a pure function `ParseConsoleLine(std::string_view) -> std::optional<PendingCommand>`
  so it can be unit-tested in `tests/exporter/`.
- **No port.** Without `--port`, commands are parsed and logged, not sent.

## 4. Memory

| Item | Size | Where | Lifetime |
|---|---|---|---|
| `skin_desc_t` (staged) | ~63 KB | PSRAM (malloc ≥ 16 KB) | stage → end of `build_ui` |
| Assets | ≤ 16 × 2 MB (`SKIN_ASSET_MAX_SIZE`) | PSRAM | per skin |
| Fonts built from assets | LVGL heap | LVGL | per skin; binfont buffers are freed after creation (`skin_engine.c:255`) |
| Placeholder screen + label | < 1 KB | LVGL heap | engine lifetime |
| `skin_staged_t` struct | 136 B | stack of the dispatch caller | transient |

- **Peak during a switch.** Old skin and new skin are never resident together
  (functional D2). The one overlap is the staged descriptor (~63 KB) while the
  old skin is still loaded, which is negligible.
- **Rollback.** The failed skin's partial assets are released (step 6) before
  the previous skin is reloaded, so the peak is still one skin.
- **Fragmentation.** Repeated 2 MB PSRAM alloc/free can fragment the heap. It
  is covered by NFR-2 and checked by logging `heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM)`
  in the switch log line.

## 5. Concurrency and locking contract

| Function | LVGL lock | Thread (fw) |
|---|---|---|
| `skin_catalog_*` | not needed | any |
| `skin_engine_stage` / `skin_staged_discard` | not needed | any |
| `skin_engine_commit` / `switch` / `reload` / `show_error` | **required** | render loop (Core 0) |
| `render_engine_refresh_all` | **required** | render loop |
| `skin_catalog_write_active` | not needed; called with it held in practice | render loop |

**Staging.** In the firmware, staging happens in dispatch with the lock
already held. It *could* run unlocked, but the gain is small (one ~5–50 KB
JSON read), and moving it out of the drain loop would break FR-8 ordering. It
is kept in place on purpose.

**Stack.** A switch runs through this chain:

- command dispatch;
- `skin_engine_commit()`;
- asset load through FatFS;
- the LVGL build;
- logging.

That chain overflowed `app_main`'s 3584-byte main task on hardware
(`***ERROR*** A stack overflow in task main`) as soon as a skin loaded fonts.
The render loop therefore runs in its own task, `render`, created with an
explicit 8 KB stack on Core 0, the core the loop always ran on. It does not
depend on `CONFIG_ESP_MAIN_TASK_STACK_SIZE` in whatever `sdkconfig` is in use.
`app_main` returns after boot. Measured high-water mark: about 3.5 KB used
(4700 B free) switching to a 10-asset skin.

A second fix: `engine_ensure_asset()` no longer copies the asset registry
into a ~1 KB stack array. The boot-time load still runs on `app_main`'s stack.

**Watchdog.** The render task blocks on SDMMC DMA semaphores during
`fread`, so IDLE0 still runs. The LVGL task (Core 1) blocks on the lock, so
IDLE1 runs. A switch cannot starve the 5 s TWDT unless a single `fread`
stalls, which would already be a hardware fault.

**UART during a switch.** The parser keeps running on Core 1.

- Telemetry is latest-wins, so nothing is lost (FR-10).
- The command FIFO holds 8. The host's 3× repeats are deduped *before* they
  enqueue, so 8 real commands fit within a 1–3 s switch.
- Overflow drops the newest command and bumps the existing counter. This is
  acceptable.

## 6. Display handling during a switch (firmware)

The backlight goes off before teardown and the LCD is resynced afterwards.
This is the same fix the boot path uses for the same root cause: PSRAM
contention between SDMMC DMA and the RGB DMA.

- **Holding the LVGL lock through the load** means LVGL writes no new frames.
  The panel keeps scanning out the last framebuffer, which is the old skin and
  is dark behind the backlight.
- **The 200 ms delay after unlock** lets LVGL render the new skin into both
  buffers (direct mode, 2 buffers) before `waveshare_rgb_lcd_restart()`. This
  is the same reason as at boot (`fw/main/main.c:338-343`).
- **Escalation if tearing still shows after the resync:**
  1. lower the pixel clock during the load (`waveahre_rgb_lcd_set_pclk()` exists
     but is unused);
  2. drop SDMMC to 20 MHz while loading.

  Neither is planned for v1. Only do them if hardware testing demands it.

## 7. Error handling matrix

| Failure | Detected in | Outcome | Backlight | Persist |
|---|---|---|---|---|
| Bad or empty name, path too long | `name_from_args` / `resolve` | log W, nothing touched | untouched | no |
| Dir or `skin.json` missing, JSON invalid, schema limits | `stage` | log W, nothing touched | untouched | no |
| Same skin (not forced) | `commit` step 1 | `NOOP` | off → back on at once | no |
| Asset missing, corrupt or too big; PSRAM OOM | `load_assets_from_desc` | rollback → `ROLLED_BACK`, else `FAILED` | off → resync → restore | no |
| Widget build failure | `build_ui` | same as above | same | no |
| SD pulled mid-switch | asset read or rollback | `FAILED` → error screen | same | no |
| `.active` write fails | `write_active` | log W; the switch itself stays OK | — | — |
| `.active` corrupt or invalid name | `read_active` | ignored, next boot candidate | — | — |

## 8. Testing

### 8.1 Host unit tests (`tests/`, no LVGL)

- **`tests/skin_engine/test_skin_catalog.c`** (new):
  - name validation table: valid names; `""`; 33 chars; `.`, `..`, `.hidden`;
    `a/b`, `a\b`; `\x01`; `ñ`;
  - `name_from_args`: NUL-padded 32, exact-length, all-NUL, `arg_len` 0, 32
    bytes with no NUL, 40 bytes with a NUL after position 32;
  - `resolve` truncation at `out_len` boundaries;
  - `.active` round trip, trailing whitespace, invalid contents;
  - `select_boot` order against a temp dir tree built in the test with `mkdir`
    and `fopen`.
- **`tests/render_engine/test_render_bindings.c`:** add a test that
  `refresh_all` applies a valid-but-not-dirty group and does not consume dirty
  bits. It runs in both the debug and release builds.
- **`tests/exporter/test_console_commands.cpp`** (new): `ParseConsoleLine`
  cases, plus round-trips of the packets it produces through `telemetry_core`.

### 8.2 Integration test with real LVGL (simulation build)

`tests/` is deliberately LVGL-free (root `CMakeLists.txt:101`), so the
switch-and-rollback logic is tested in the **simulation build** instead.

- **Target:** `simulation/tests/test_skin_switch.c` → target `test_skin_switch`,
  added under `BUILD_SIMULATION`. It links `lvgl`, `skin_engine`,
  `render_engine` and `telemetry` from `cmake/SharedLibraries.cmake`, and uses a
  headless display (`lv_display_create(1024, 600)` + a no-op flush). It is
  registered with `add_test` when `ENABLE_TESTING=ON`.
- **Fixtures** in `simulation/tests/fixtures/skins/`:
  - `a/`, `b/` — valid, with at least one font and one image each;
  - `bad_json/`;
  - `missing_asset/` — valid JSON referencing an absent font.
- **Cases:**
  - A → B → OK: `screens[0]` is active, bindings are re-registered, `.active` = `b`.
  - A → `bad_json` → stage error; A's screens are untouched, with **pointer
    equality** on `screens[0]`.
  - A → `missing_asset` → `ROLLED_BACK`; A is rebuilt and `fallback_active` is false.
  - A → `missing_asset` with A's dir then removed → `FAILED`; the placeholder is
    active and `fallback_active` is true; then → B gives OK.
  - B → B (not forced) → `NOOP`; B → reload → OK.
  - **NFR-2:** 100 × (A ↔ B), with rollbacks, rejections and reloads mixed
    in. The number of live heap blocks must return exactly to its post-warm-up
    baseline.
    - LVGL uses `LV_STDLIB_CLIB` and the desktop `heap_caps_malloc()` is
      `malloc()`, so every allocation a skin makes goes through `malloc`/`free`.
    - The test counts them by wrapping those at link time
      (`-Wl,--wrap=malloc,...`). This works on MinGW, where ASan is unavailable.
    - `-DASAN=ON` still applies on Linux for use-after-free detection.
    - Each switch is followed by a full `lv_refr_now()`, so a font or image
      freed while still on screen is read during the draw.
- **Build wiring:**
  - The test is built when `ENABLE_TESTING=ON` together with `BUILD_SIMULATION`.
  - The root `CMakeLists.txt` now calls `enable_testing()` *before*
    `add_subdirectory(simulation)`. Otherwise tests registered in
    subdirectories never reach the root `CTestTestfile`.

### 8.3 Hardware checklist (manual)

- **Skins.** `tools/make_hwtest_skins.ps1 -Destination <sd>:\skins` writes the
  test set: `test_skin`, `dark` (valid, two screens, a 230 KB font and an
  image), `broken` (invalid JSON, S3) and `halfbroken` (a missing font, S4/S5).
- **Logs.** The dash logs on UART0, the same port the exporter holds, and the
  exporter has no RX path, and `idf.py monitor` cannot open the port at the
  same time. Until a test harness owns the port (sends commands, parses a
  firmware built with INFO logs; planned as HIL tests), the checks below that
  read the log — PSRAM per switch, duration — cannot run alongside the console.
  The outcomes on screen are checked by eye.
- S1–S12 from the functional spec, using the exporter console.
- 50 × `skin a` / `skin b` via the console, logging PSRAM free size and the
  largest free block per switch. They must stabilise.
- Visual check: no persistent tearing or shift after a switch, including a
  switch while telemetry streams at full rate.
- Timing: the log's switch duration is under 3 s for the largest test skin (NFR-1).

## 9. Risks

| Risk | Likelihood | Mitigation |
|---|---|---|
| LCD desync persists after a hot switch (boot fix insufficient at runtime) | Medium | §6 escalation: pclk drop, then SDMMC 20 MHz. The hardware checklist catches it early. |
| PSRAM fragmentation after many switches → OOM on a large asset | Low–Med | Largest-free-block logging; rollback keeps the dash usable. The long-term fix is a fixed asset arena, out of scope. |
| `lv_binfont_create_from_buffer` allocations in the LVGL heap not fully released by `lv_binfont_destroy` | Low | The NFR-2 integration test measures `lv_mem_monitor`. |
| `.active` write during active LCD DMA glitches the display | Low | The write happens while the backlight is off, before the resync. |
| Staging under the lock stalls the UI for a big JSON | Low | JSON files are tens of KB. Measure; staging can move outside the lock later if needed (see §5). |

## 10. Files touched

| File | Change |
|---|---|
| `fw/components/skin_engine/include/skin_catalog.h`, `src/skin_catalog.c` | **new** |
| `fw/components/skin_engine/include/skin_engine.h`, `src/skin_engine.c` | stage/commit/switch/reload/show_error, placeholder, parse/load split |
| `fw/components/skin_engine/CMakeLists.txt` | register `skin_catalog.c` |
| `fw/components/skin_engine/Kconfig` | **new**: root + default skin |
| `fw/components/render_engine/include/render_engine.h`, `render_engine.c` | `render_engine_refresh_all()` |
| `fw/main/main.c` | `dash_ctx_t`, `SET_SKIN`/`RELOAD_SKIN`, backlight tracking, post-unlock resync, boot selection, error screen |
| `simulation/src/main.c` | same dispatch, `--skins-root`, boot selection, F5, "Next >" always |
| `cmake/SharedLibraries.cmake` | add `skin_catalog.c` |
| `tests/CMakeLists.txt`, `tests/skin_engine/test_skin_catalog.c`, `tests/render_engine/test_render_bindings.c` | host tests |
| `simulation/CMakeLists.txt`, `simulation/tests/test_skin_switch.c`, `simulation/tests/fixtures/skins/*` | integration test |
| `telemetry_exporter/console/*`, `telemetry_exporter/main.cpp`, `telemetry_exporter/CMakeLists.txt`, `tests/exporter/test_console_commands.cpp` | host trigger |
| `.gitignore` | `simulation/assets/.active` |
| `README.md`, `CLAUDE.md` | skins root, `.active`, console commands; drop "skin_engine (WIP)" wording where no longer true |
