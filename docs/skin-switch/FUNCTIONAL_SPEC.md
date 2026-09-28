# Dynamic Skin Switching — Functional Specification

| | |
|---|---|
| Status | Draft |
| Scope | Firmware (ESP32-S3), desktop simulation, telemetry exporter (host trigger only) |
| Related | #18 (Skin Unload, Switch — closed without `skin_engine_switch()`), #46 (TELEM_PKT_SYSTEM), #48 (safe teardown), #23 (missing-asset crash), #47 (HID → system commands) |
| Technical counterpart | [TECHNICAL_SPEC.md](TECHNICAL_SPEC.md) |

---

## 1. Problem

A skin is a directory on the SD card (`skin.json` + font/image assets) that
defines every screen the dash shows. Today the dash can only ever show **one
skin, chosen at compile time**:

- Firmware boots `"/sdcard/skins/test_skin"`, a string literal in `fw/main/main.c`.
- The simulation takes `--skin <dir>` once at startup.
- The wire protocol already defines `SYS_CMD_SET_SKIN (0x03)` and
  `SYS_CMD_RELOAD_SKIN (0x04)`, but both dispatchers log *"not supported yet —
  ignored"*.

To change the look of the dash, the user has to reflash the firmware or
restart the simulation. The teardown half of the switch already exists and is safe (#48). What is missing is
building the replacement skin, deciding which skin to boot, and giving the
host a way to ask for a switch.

## 2. Goals

1. Switch the active skin **at runtime, by name**, without rebooting or reflashing.
2. Reload the current skin from storage (the dev loop when you edit `skin.json`).
3. Boot into the **last skin the user chose** instead of a hardcoded path.
4. A bad skin must never leave the dash in a crashed, frozen or blank-forever state.
5. The firmware and simulation behave the same way.

## 3. Non-goals

- Downloading or uploading skins over serial. Skins still get onto the SD card by hand.
- A browsing UI on the dash, like an on-screen skin picker.
- Sending acknowledgements back to the host. The protocol has no RX path, see #46.
- Hardware buttons or HID mapping. That is #47, and it will consume this feature.
- Fixing #23 (a missing asset fails the whole skin). This spec *contains* that
  failure (rollback) but does not change per-asset fallback behaviour.
- Animated transitions between skins.

## 4. Concepts

| Term | Meaning |
|---|---|
| **Skins root** | Directory holding all skins. Firmware: `/sdcard/skins` (configurable). Simulation: the parent of `--skin`, or `--skins-root`. |
| **Skin name** | Name of a sub-directory of the skins root, 1–32 chars. It is the only thing the host sends, never a path. |
| **Active skin** | The skin currently built on screen. |
| **Persisted skin** | The skin name stored on the SD card, used at the next boot. |
| **Error screen** | A built-in screen that needs no SD assets, shown when no skin can be loaded. |

## 5. Actors and triggers

| Trigger | Source | Command |
|---|---|---|
| Host request | Telemetry exporter → serial → `TELEM_PKT_SYSTEM` | `SET_SKIN <name>`, `RELOAD_SKIN` |
| Developer, simulation | Keyboard in the SDL window | `F5` → `RELOAD_SKIN` |
| Boot | Firmware / simulation start-up | Implicit "load the persisted skin" |

Every runtime trigger goes through the **same dispatch path** as a command off
the wire, as the simulation's "Next >" button already does.

## 6. Functional requirements

Priority: **M** = must, **S** = should.

### Switching

- **FR-1 (M) — SET_SKIN.** On `SET_SKIN <name>`, the dash replaces the active
  skin with `<skins root>/<name>`. Afterwards it shows **screen 0** of the new
  skin.
- **FR-2 (M) — RELOAD_SKIN.** On `RELOAD_SKIN`, the dash rebuilds the active
  skin from storage, picking up any edits. It returns to screen 0.
- **FR-3 (M) — Name validation.** A name is rejected with a warning, and nothing
  changes, when any of these is true:
  - it is empty or longer than 32 characters;
  - it contains `/`, `\` or a control character;
  - it is `.` or `..`, or starts with `.`;
  - it contains characters outside `[A-Za-z0-9 _.-]`;
  - it starts or ends with a space, or ends with `.`. FAT strips these, so
    `"dark "` would open `dark` while comparing unequal to it.

  The argument may be NUL-padded to 32 bytes or sent at its exact length. Both
  forms are accepted.
- **FR-4 (M) — Validate before tearing down.** The dash checks that the target
  skin exists and that its `skin.json` parses **before** touching the current
  skin. If the check fails (unknown name, missing file, invalid JSON, too many
  screens or widgets), the command is rejected, the current skin stays up
  untouched, and nothing flickers.
- **FR-5 (M) — Rollback.** If the switch fails *after* the old skin was
  removed (an asset missing or corrupt, out of memory, widget build failure),
  the dash automatically reloads the **previous** skin.
- **FR-6 (M) — Error screen.** If the rollback also fails, or at boot when no
  skin can be loaded, the dash shows the built-in error screen. The screen says
  which skin failed and why ("missing asset", "no SD card", …). From the error
  screen, a later `SET_SKIN` or `RELOAD_SKIN` can still recover without a reboot.
- **FR-7 (M) — Same skin.** `SET_SKIN` naming the skin already active is a
  no-op and is logged. Use `RELOAD_SKIN` to force a rebuild. Exception: when
  the error screen is showing, the name is loaded.
- **FR-8 (M) — Order is preserved.** Commands queued after a `SET_SKIN` apply to
  the **new** skin. For example, `SET_SKIN dark` followed by `SET_SCREEN 2` ends
  on screen 2 of `dark`.

### Behaviour around the switch

- **FR-9 (M) — No stale values.** Right after a switch, every bound widget shows
  the latest known telemetry value. It does not wait for the next packet of that
  group. This matters for rare packets such as `session_id` (track or car name).
- **FR-10 (M) — Telemetry continues.** Serial parsing is never paused. Values
  that arrive during the switch are not lost: the latest value wins, as usual.
  Commands that arrive during the switch are executed afterwards, in order.
- **FR-11 (M, firmware) — Display during the switch.** The backlight is off for
  the duration of the switch, which hides any tearing while the SD card is read.
  Afterwards it is restored to its **previous** state. If the host had turned it
  off with `SET_BACKLIGHT 0`, it stays off.
- **FR-12 (S) — Debug overlay survives.** In debug builds, the binding overlay
  keeps working and reflects the new skin's bindings.

### Boot and persistence

- **FR-13 (M) — Boot skin is not hardcoded.** At boot the dash picks the first
  option that works:
  1. the persisted skin name;
  2. the configured default name (firmware: Kconfig; simulation: `--skin`, which
     always takes precedence in the simulation);
  3. the first sub-directory of the skins root that contains a `skin.json`,
     in alphabetical order;
  4. the error screen.
- **FR-14 (S) — Persist on success.** After a successful `SET_SKIN`, the new
  name is saved so the next boot uses it. A failed or rolled-back switch does not
  change the persisted name. `RELOAD_SKIN` does not write.

### Simulation and host

- **FR-15 (M) — Simulation parity.** The simulation supports `SET_SKIN`,
  `RELOAD_SKIN`, rollback, the error screen and persistence exactly as the
  firmware does, with no backlight handling.
- **FR-16 (S) — Simulation hotkey.** `F5` in the simulation window triggers
  `RELOAD_SKIN`.
- **FR-17 (S) — Host trigger.** While the exporter is streaming, it accepts
  console commands on stdin: `skin <name>`, `reload`, `screen <n>`. It sends the
  matching system command with the usual repeat-and-dedupe scheme. This is the
  minimum needed to use the feature on real hardware until #47 lands.

### Observability

- **FR-18 (M) — Logging.** Every switch logs:
  - start: from/to and trigger (seq);
  - outcome: ok / rejected / rolled back / error screen;
  - duration in ms;
  - PSRAM and heap free before and after.

## 7. Scenarios

| # | Given | When | Then |
|---|---|---|---|
| S1 | `default` active, `dark` valid on SD | `SET_SKIN dark` | Backlight goes off, then comes back on showing `dark`, screen 0, with current values. `dark` is persisted. |
| S2 | `default` active | `SET_SKIN nope` (no such dir) | Warning logged. `default` stays on screen with no flicker. Persisted name unchanged. |
| S3 | `default` active, `broken` has invalid JSON | `SET_SKIN broken` | Same as S2 (rejected at validation). |
| S4 | `default` active, `halfbroken` JSON OK but a font is missing | `SET_SKIN halfbroken` | Brief blackout, then `default` is back (rollback). Error logged. Persisted name unchanged. |
| S5 | As S4, and the SD card was pulled mid-switch | `SET_SKIN halfbroken` | Rollback fails → error screen with a reason. A later `SET_SKIN default` (after reinsert) recovers. |
| S6 | `default` active | `SET_SKIN ../../etc` | Rejected by name validation. Nothing touched. |
| S7 | `default` active, on screen 2 | `SET_SKIN dark`, `SET_SCREEN 1` in one poll window | Ends on `dark`, screen 1. |
| S8 | `dark` active | `SET_SKIN dark` | No-op, logged. |
| S9 | Editing `dark/skin.json` in the simulation | Press `F5` | Edits appear. Still on `dark`, screen 0. |
| S10 | Persisted `dark` deleted from SD | Boot | Falls back to the configured default, then to the first valid skin, then to the error screen. |
| S11 | No SD card | Boot | Error screen "No SD card". A `SET_SKIN` after reinsertion is out of scope: there is no hot-mount, see §9. |
| S12 | Backlight turned off by host | `SET_SKIN dark` | Switch completes and the backlight stays off. |

## 8. Non-functional requirements

- **NFR-1 — Duration.** A typical skin (≤ 2 MB of assets) switches in **< 3 s**
  on hardware and **< 500 ms** in the simulation.
- **NFR-2 — No leaks.** 100 consecutive switches between two skins leave PSRAM,
  internal heap and LVGL memory back at their baseline, within a small
  fragmentation tolerance.
- **NFR-3 — No crash** under any combination of the §7 inputs. Malformed input
  over the wire must never reach an assert or a dangling pointer.
- **NFR-4 — Telemetry throughput** outside a switch is unchanged. No framing or
  protocol change: the opcodes and argument format are already frozen by #46.

## 9. Out of scope and known limitations

- Hot-mounting the SD card after a boot without one. Recovering from S11
  requires a reboot. The `REBOOT` command already exists.
- Listing the available skins to the host. There is no RX path.
- On-dash skin picker UI.
- Per-asset fallback when an asset is missing (#23).
- During a switch the firmware UI is frozen and the screen is dark for up to NFR-1.
  This is accepted; see TECHNICAL_SPEC §6 for why the backlight is off.

## 10. Decisions taken (confirm or override)

| # | Decision | Alternative rejected | Why |
|---|---|---|---|
| D1 | Skins are addressed **by directory name**, never by index or path | Index into a sorted listing | The wire format already carries a 32-char name (#46). Indices shift when a skin is added to the SD card, and the host cannot list skins. |
| D2 | **Unload, then load** (one skin in memory) | Build the new skin next to the old, swap, then free | Assets can reach 16 × 2 MB. PSRAM (8 MB on the target board, 2.4–3.6 MB of it RGB framebuffers) cannot guarantee room for two skins. FR-4 pre-validation removes the most common failures before the old skin is touched. |
| D3 | Backlight **off** during the switch | Show a "Loading…" screen | SD reads contend with the LCD DMA for PSRAM bandwidth (docs/lcd-boot-investigation.md). Boot already hides this with backlight off plus an LCD resync; the switch reuses that proven sequence. |
| D4 | Persist the skin name to a file **on the SD card** | NVS | NVS writes go to internal flash, which suspends the PSRAM cache that the RGB LCD needs (`CONFIG_SPIRAM_XIP_FROM_PSRAM` is off). The SD card is already where the skins live. |
| D5 | Screen index resets to 0 on switch | Keep the index | Screen *N* in one skin has no relation to screen *N* in another. |
| D6 | Host trigger = **stdin console in the exporter** | One-shot CLI | On Windows the COM port is exclusive: a second process cannot open it while the exporter streams. |
