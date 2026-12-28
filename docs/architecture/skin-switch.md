# Skin switching

How the dash changes skin at runtime (`SET_SKIN <name>`, `RELOAD_SKIN`), picks the
skin to boot, and recovers when a skin is broken. It is the same code on the firmware and
in the simulation. The original design, with requirements FR-1…FR-18 and NFR-1…NFR-4 that
older comments may still cite, is in the
[specs as of b3d9571](https://github.com/emaforlin/deltasim/tree/b3d9571/docs/skin-switch).

## Pieces

| Piece                         | Where                                                        | Job                                                                         |
| ----------------------------- | ------------------------------------------------------------ | --------------------------------------------------------------------------- |
| `skin_catalog`                | `libs/skin_engine/include/skin_catalog.h`                    | Names, paths, `.active`, boot order. Pure C: no LVGL, no FreeRTOS.          |
| `skin_engine` stage / commit  | `libs/skin_engine/include/skin_engine.h`                     | Parse without LVGL, then tear down and build under the lock, with rollback. |
| `render_engine_refresh_all()` | `libs/render_engine/include/render_engine.h`                 | Writes every valid group once into the new widgets.                         |
| `dash_app_dispatch()`         | `libs/dash_app/dash_app.c`                                   | The whole switch, once for both platforms.                                  |
| Platform hooks                | `fw/main/main.c` (`hook_before_commit`, `hook_after_commit`) | Firmware only: backlight and LCD resync. The simulation passes none.        |

## Flow

```mermaid
sequenceDiagram
    participant UART as uart_task (Core 1)
    participant Q as command FIFO
    participant App as render task → dash_app (Core 0, LVGL lock held)
    participant SE as skin_engine
    participant SD as SD card
    participant LCD as backlight / RGB panel

    UART->>Q: SET_SKIN "dark" (seq n)
    App->>Q: take_command()
    App->>App: skin_catalog_name_from_args() + resolve()
    App->>SE: skin_engine_stage(dir)  [no LVGL]
    SE->>SD: read + parse skin.json
    alt invalid
        SE-->>App: error → log, nothing touched
    else already the active skin (not forced)
        App->>App: log, discard, no hooks run
    else valid
        App->>LCD: before_commit: backlight off
        App->>SE: skin_engine_commit(staged)
        SE->>SE: placeholder screen up, unload old
        SE->>SD: load assets (PSRAM)
        SE->>SE: build UI, show page 0
        alt failure
            SE->>SD: rebuild the previous skin (rollback)
            SE->>SE: or show the error screen
        end
        App->>App: render_engine_refresh_all()
        App->>SD: write .active (OK and SET_SKIN only)
        App->>App: after_commit: resync_pending = true
    end
    App->>App: drain the rest of the FIFO, poll, unlock
    App->>LCD: if resync_pending: 200 ms → lcd_restart → restore backlight
```

- **Two phases.** `skin_engine_stage()` reads and parses `skin.json` with no LVGL and no
  side effects. Only a valid staged skin reaches `skin_engine_commit()`. Broken JSON is
  rejected before anything on screen changes, and the backlight never flickers for it.
- **A missing skin falls back to the boot default.** When staging returns `ESP_ERR_NOT_FOUND`
  (no `skin.json`, or one that cannot be opened), `SET_SKIN` logs a warning and runs the same
  stage, is-current, commit, persist sequence on the default (`CONFIG_SKIN_ENGINE_DEFAULT_SKIN`
  on the board, `test_skin` in the simulation), so `.active` gets the default's name. This is
  what lets a host that maps cars to skins (`car_skins` in the exporter) send `default` for a
  car it has no skin for. If the default is missing too, or is already on screen, the current
  skin stays and no error screen appears. A malformed skin (`ESP_FAIL`) is still rejected with
  no fallback. The command carries no origin, so a mistyped `skin <name>` lands on the default
  as well.
- **The switch runs inside the drain loop, with the LVGL lock held.** Commands queued
  after a `SET_SKIN` therefore apply to the new skin: `SET_SKIN dark` then `SET_SCREEN 1`
  ends on page 1 of `dark`. While the lock is held, LVGL renders no frames, so the CPU
  adds no PSRAM traffic while the SD DMA is busy. The frozen frame is behind the backlight.
- **The LCD resync runs after unlock**, once per loop iteration, however many switches
  were drained.

## Names, `.active` and boot

- **A skin is a directory name**, 1–32 characters from `[A-Za-z0-9 _.-]`. It cannot start
  with `.`, start or end with a space, or end with `.`, because FAT strips those and
  `"dark "` would open `dark` while comparing unequal to it. The wire argument may be
  NUL-padded to 32 bytes or sent at exact length. Name handling is the security boundary
  for wire input, which is why it lives in its own host-tested module.
- **`<root>/.active`** holds the last skin a `SET_SKIN` switched to successfully. It is
  written as `.active.tmp` → `unlink(.active)` → `rename()`, because FatFS `rename()`
  fails when the target exists. A failed, rolled-back or `RELOAD_SKIN` switch does not
  write it. A write failure is logged and does not undo the switch. A corrupt `.active` is
  ignored at boot.
- **Boot** runs through `dash_app_boot_prepare()` and `dash_app_boot_finish()` on both
  platforms, in two phases like stage/commit:
  1. `prepare` makes no LVGL call. It picks the skin, seeds `skin->skin_dir`, stages its
     `skin.json` (`skin_engine_stage()`) and loads the assets of that stage
     (`skin_engine_load_staged_assets()`). Two steps, so the error screen can say which file
     was at fault.
  2. `finish` runs with LVGL up and its lock held. It builds the UI
     (`skin_engine_build_ui()`) and shows the error screen whenever nothing ended up
     loaded.

  The skin is `--skin <dir>` if given (`explicit_dir`), else `skin_catalog_select_boot()`:
  `.active`, then the default name, then the first directory in alphabetical order that
  holds a `skin.json`. `skin_dir` is seeded even when `skin.json`, the assets or the build fail, so
  `RELOAD_SKIN` retries the boot skin from the error screen. With no storage, no skin or a
  path that does not fit `SKIN_DIR_MAX` there is nothing to retry and `skin_dir` stays empty.
  - Firmware: root `CONFIG_SKIN_ENGINE_ROOT` (`/sdcard/skins`), default
    `CONFIG_SKIN_ENGINE_DEFAULT_SKIN` (`test_skin`). `prepare` runs before LCD init, so the
    SD reads happen in the safe window (see [LCD boot investigation](../investigations/lcd-boot-investigation.md));
    `finish` runs after `lvgl_port_init()`. The LCD and LVGL bring-up stay in `app_main`, between the two.
  - Simulation: `--skins-root <dir>`. `make sim` passes `simulation/skins`; the binary alone defaults to `./skins`, relative to the working directory. `--skin <dir>` boots
    that directory, makes its parent the root and ignores `.active`. A `--skins-root` too long
    for `SKIN_DIR_MAX` is logged and ignored: the root becomes `--skin`'s parent, else
    `./skins`. It calls `prepare` and `finish`
    back to back. F5 sends `RELOAD_SKIN` through the same dispatch.
  - Error screens, all produced in `libs/dash_app/dash_app.c`:

    | Situation                                  | Text                                       |
    | ------------------------------------------ | ------------------------------------------ |
    | Storage unavailable (firmware: no SD card) | `No SD card`                               |
    | No skin under the root                     | `No skin found under\n<root>`              |
    | Resolved path >= `SKIN_DIR_MAX`            | `Skin path too long:\n<name or dir>`       |
    | `skin.json` or an asset fails to load      | `Skin '<name>' failed to load\n(<reason>)` |
    | UI build fails                             | `Skin '<name>' failed to build`            |

    `<reason>` is `skin_engine_stage_error_str()` when `skin.json` is missing or invalid
    (`missing skin.json`, `invalid skin.json`), else `skin_engine_load_error_str()`, the same
    text `skin_engine_commit()` shows for a failed runtime switch.

## `skin_engine_commit()`

| Result                    | Meaning                                                                                                                                      |
| ------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------- |
| `SKIN_SWITCH_OK`          | New skin built, page 0 shown.                                                                                                                |
| `SKIN_SWITCH_NOOP`        | Same directory, loaded, not on the error screen, not forced. `dash_app` catches this first with `skin_engine_is_current()`, so no hook runs. |
| `SKIN_SWITCH_REJECTED`    | Only from `skin_engine_switch()` / `reload()`: staging failed, nothing touched.                                                              |
| `SKIN_SWITCH_ROLLED_BACK` | The new skin failed after the old one was gone; the previous one is rebuilt.                                                                 |
| `SKIN_SWITCH_FAILED`      | Nothing could be built: the error screen is up and `fallback_active` is set.                                                                 |

The order inside a commit:

1. Show the built-in **placeholder screen**. LVGL must never be left with the active
   screen deleted: deleting it sets `disp->act_scr = NULL`. The placeholder is created
   once, uses only `LV_FONT_DEFAULT` (no SD), and is never in `pages[]`, so unloading
   a skin never deletes it.
2. Unload the old skin (bindings, then widgets, then assets, #48).
3. Load the staged skin's assets and build its UI.
4. On failure: unload the partial state, rebuild the previous skin when there was one and
   it is a different directory, otherwise show the error screen with the reason.

The error screen says which skin failed and why: asset loads return the real
`skin_asset_load()` error, or `ESP_ERR_NO_MEM` when the registry is full. A later
`SET_SKIN` or `RELOAD_SKIN` recovers from it without a reboot. While it is up,
`page_count == 0`, so `SET_SCREEN` and `CYCLE_SCREEN` warn and do nothing.
`RELOAD_SKIN` of a skin whose assets broke cannot roll back (same directory) and ends on
the error screen. A JSON that broke is still caught at stage time and the skin stays up.

## Locking and threads

| Function                                                  | LVGL lock                    | Thread (firmware)    |
| --------------------------------------------------------- | ---------------------------- | -------------------- |
| `skin_catalog_*`                                          | not needed                   | any                  |
| `skin_engine_stage` / `skin_staged_discard`               | not needed                   | any                  |
| `skin_engine_commit` / `switch` / `reload` / `show_error` | **required**                 | render task (Core 0) |
| `render_engine_refresh_all`                               | **required**                 | render task          |
| `skin_catalog_write_active`                               | not needed; held in practice | render task          |

- **Staging runs under the lock anyway.** It is one 5–50 KB JSON read, and moving it out
  of the drain loop would break the ordering of later commands.
- **Stack.** Dispatch → commit → FatFS asset load → LVGL build → logging overflowed
  `app_main`'s 3584-byte task on hardware. The loop therefore runs in its own `render`
  task with an explicit 8 KB stack on Core 0, independent of
  `CONFIG_ESP_MAIN_TASK_STACK_SIZE`. Measured high-water mark: about 3.5 KB used with a
  10-asset skin.
- **Watchdog.** The render task blocks on SDMMC DMA semaphores during `fread`, so IDLE0
  runs. The LVGL task blocks on the lock, so IDLE1 runs.
- **UART keeps running** on Core 1. Telemetry is latest-wins, so nothing is lost. The
  command FIFO holds 8 entries, deduplicated before they enqueue. An overflow drops the
  newest command and bumps a counter.

## Display during a switch (firmware)

SD reads into PSRAM contend with the RGB DMA and desync or tear the panel
([investigation](../investigations/lcd-boot-investigation.md)). A switch repeats the boot fix:

- `before_commit` turns the backlight off, only once a teardown is really coming.
- `.active` is written while the backlight is still off.
- `after_commit` sets `resync_pending`. After unlock, the render loop waits 200 ms, so LVGL
  renders the new skin into both buffers. Then it calls `waveshare_rgb_lcd_restart()` and
  restores the backlight to its **previous** state. A backlight the host turned off stays
  off.
- If tearing ever survives the resync, two fixes are left: lower the pixel clock during
  the load (`waveahre_rgb_lcd_set_pclk()` exists, unused), then drop SDMMC to 20 MHz.

## Memory

- **One skin in memory.** Unload, then load. Assets can reach 16 × 2 MB, and PSRAM is
  8 MB with 2.4–3.6 MB of framebuffers, so building the new skin next to the old is not
  guaranteed to fit. The only overlap is the staged `skin_desc_t` (~63 KB, PSRAM because
  `malloc` ≥ 16 KB goes there).
- **Rollback** frees the failed skin's partial assets before rebuilding the previous one,
  so the peak stays at one skin.
- **Fragmentation** from repeated 2 MB allocations is the open risk. The firmware's switch log
  line reports PSRAM free before and after and the largest free block. The long-term fix would be a fixed asset arena.

## Decisions

| Decision                                               | Instead of              | Why                                                                                                                    |
| ------------------------------------------------------ | ----------------------- | ---------------------------------------------------------------------------------------------------------------------- |
| Address skins by directory name                        | an index into a listing | The wire already carries a 32-char name (#46). Indices shift when a skin is added, and the host cannot list skins.     |
| Backlight off during the switch                        | a "Loading…" screen     | Anything drawn would tear during the SD reads, and boot already proved the backlight-off + resync sequence.            |
| Persist to `.active` on the SD card                    | NVS                     | NVS writes go to internal flash and suspend the PSRAM cache the RGB LCD needs (`CONFIG_SPIRAM_XIP_FROM_PSRAM` is off). |
| Reset to page 0                                        | keep the page index     | Page N of one skin has nothing to do with page N of another.                                                           |
| Host trigger is the exporter's stdin console (and GUI) | a one-shot CLI          | The COM port is exclusive on Windows: a second process cannot open it while the exporter streams.                      |

## Tests and limits

- Host, no LVGL: `tests/skin_engine/` (`skin_catalog`), `tests/render_engine/`
  (`refresh_all` applies valid groups without consuming dirty bits), `tests/dash_app/`.
- Real LVGL: `simulation/tests/test_skin_switch.c` (`test_skin_switch`) builds throwaway
  skins and covers OK, rejection (pointer-equal pages afterwards), rollback, error
  screen and recovery, NOOP and reload. It also runs 100 mixed switches and checks that
  live heap blocks return to the baseline, counted by wrapping `malloc`/`free` at link
  time so it works on MinGW too.
- Hardware: the L4s cases in the [E2E test plan](../guides/e2e-test-plan.md).
- Not supported: hot-mounting an SD card inserted after boot (reboot instead), listing
  skins to the host (no RX path), per-asset fallback (#23). A switch blanks the firmware
  screen for up to ~3 s.
