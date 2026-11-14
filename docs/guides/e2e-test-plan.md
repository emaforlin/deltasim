# End-to-End Test Plan

Validates the full data path — game → telemetry exporter → serial link → dashboard —
before treating the project as release-ready. Organized as a pyramid: each level
reuses the setup of the level below it and adds one more real component, so a
failure at level N can usually be narrowed down by re-running level N-1.

```
Game (ACC)
  └─▶ IGameProvider::Poll()            [telemetry_exporter, Windows]
        └─▶ TelemetryPump::Tick()  poll → curate → pack → send
              └─▶ Serial (COM port)
                    └─▶ UART                              [ESP32-S3 firmware]
                          └─▶ telemetry_consumer (parser)
                                └─▶ render_engine ──▶ LVGL labels on the RGB LCD
```

`simulation/` mirrors the firmware's consumer + render_engine + skin_engine on
desktop (SDL2), and can ingest either synthetic data or a real serial stream —
that's what makes levels L1/L2 possible without hardware.

## 1. Test levels

| Level | Components exercised                                                                    | Machine(s) needed                                                            | Command                                       |
| ----- | --------------------------------------------------------------------------------------- | ---------------------------------------------------------------------------- | --------------------------------------------- |
| L0    | Host unit tests: `telemetry_consumer`, `render_formatters`, `skin_parser`/`skin_assets` | any (Linux/macOS)                                                            | `make test`                                   |
| L1    | Simulation + built-in synthetic telemetry generator                                     | Linux/macOS                                                                  | `make config && make build && make sim`       |
| L2    | Simulation + real serial framing (no exporter)                                          | Linux/macOS + `socat`                                                        | `make sim SERIAL=/dev/pts/N`                  |
| L3    | Exporter (real ACC) → virtual serial → Simulation                                       | Windows (exporter+ACC) + Linux/macOS (sim), or both on Windows via `com0com` | `make config-exporter && make build-exporter` |
| L4    | Exporter (real ACC) → USB-UART cable → real ESP32-S3 hardware                           | Windows (exporter+ACC) + ESP32-S3 board                                      | `idf.py -p /dev/ttyUSB0 flash monitor`        |

Run L0 before every session at every other level — it's cheap and catches
protocol-struct or parser regressions before they waste time on hardware.

**Known gap:** there is no automated bridge for L3 today. On Linux, bridge two
`socat` ptys and let the exporter (if cross-compiled/run under Wine — untested)
or a captured packet replay feed one end. In practice L3 is most reliably done
on Windows with [com0com](https://com0com.sourceforge.net/) creating a virtual
COM pair, exporter writing to one end, simulation (WSL, pointed at the mapped
`/dev/ttySx`) or a serial monitor reading the other. If that friction isn't
worth it, it's acceptable to fold L3's checks into L4 and go straight to
hardware — call this out in the report if skipped.

### Recording & replay — reusing a real session across test runs

The exporter now supports `telemetry_exporter --record <path.trec>`, which
captures every packet it builds (`Recorder`, in `telemetry_exporter/io/recorder/`)
independent of whether `Serial` is connected — so you can record a real ACC
session just by driving with the exporter running, no board required. The
recording is a plain file: an 8-byte header (`"TREC"` + version) followed by
`(timestamp_ms, length, raw_framed_packet_bytes)` entries — the format is
defined once, in `libs/protocol/trec_format.h`, for both the recorder and the
replay tool.

`tools/telemetry_replay <recording.trec> <serial_device> [--fast] [--loop]`
streams a recording back out, respecting the original inter-packet timing by
default (`--fast` blasts it through instantly for quick regression checks).
Point it at:

- a `socat` pty (as in L2's setup) → feeds `make sim SERIAL=...`, turning any
  captured session into a repeatable, deterministic L2 regression fixture
  instead of hand-built frames — this is now the preferred way to run L2
  once you have at least one real recording.
- a real board's serial port directly → replays a captured ACC session into
  firmware for L4-style checks without needing the game or exporter running
  at all (useful for iterating on `render_engine`/skin changes against real
  data).

This does **not** remove the need for live L3 checks — connect/reconnect
behavior, game-not-running handling, and session-transition edge cases (L3-2,
L3-6, L3-7, L3-8, L3i-2, L3i-7, L3i-8) only exist while the game's own session
lifecycle is live and can't be captured after the fact. Recording mainly
attacks the "need the game running every time" cost of L3-3/L3-4/L3-5 and gives
L2 a realistic, non-synthetic data source.

Recordings are game-agnostic: `.trec` holds the framed protocol bytes, not
anything provider-specific, so an ACC capture and an iRacing capture replay
through the same tooling.

## 2. Test case catalog

Status values used when reporting: `PASS`, `FAIL`, `BLOCKED` (couldn't run —
say why), `SKIP` (deliberately not run this session).

### L0 — Host unit tests

| ID   | Description                             | Expected result                                                                                                                                                                                                                                                             |
| ---- | --------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ---------------------------------------------- |
| L0-1 | `make test` runs clean                  | All Unity suites pass, ctest exits 0                                                                                                                                                                                                                                        |
| L0-2 | iRacing shared-memory decoding          | `test_iracing_provider` — a synthetic irsdk region (header + variable table + rotating buffers) built in memory via `tests/stubs/windows.h`; covers buffer selection by `tickCount`, missing/car-specific variables, offsets past the buffer end, and stale-frame detection | Suite passes; no Windows and no iRacing needed |
| L0-3 | iRacing → `NormalizedTelemetry` mapping | Same suite: unit conversions (m/s→km/h, kPa→psi, s→ms), the un-shifted gear convention, session identity from the YAML, derived fuel-per-lap, and that fields iRacing doesn't publish are written explicitly rather than left holding garbage                               | Suite passes                                   |
| L0-4 | Session info YAML scanner               | `test_iracing_yaml` — key lookup, list-item lookup by `CarIdx`/`SessionNum`, truncation, quoting, CRLF                                                                                                                                                                      | Suite passes                                   |
| L0-5 | ACC → `NormalizedTelemetry` mapping     | `test_acc_provider` — ACC's three blocks handed out by name through `tests/stubs/windows.h`; covers the copied fields, the gear shift, headlights, oil temperature, delta, lap and car counts, session type and compound, each polled into a poisoned struct                | Suite passes; no Windows and no ACC needed     |
| L0-6 | AC1 → `NormalizedTelemetry` mapping, Kunos detection | `test_ac1_provider` — the same three block names, AC1's own structs; covers the copied fields, the gear shift, the fields AC1 lacks, lap count, session type, compound and stint fuel, each polled into a poisoned struct. `test_kunos_game` — which of AC1 and ACC the running executables name | Suites pass; no Windows and no AC needed |

### L1 — Simulation, synthetic data (no serial)

| ID   | Description                             | Steps                                                               | Expected result                                                                                    |
| ---- | --------------------------------------- | ------------------------------------------------------------------- | -------------------------------------------------------------------------------------------------- |
| L1-1 | Default skin boots                      | `make sim`                                                          | SDL window opens at configured resolution, default skin renders, no LVGL/log errors                |
| L1-2 | Synthetic drive cycle updates labels    | Watch for ~30s                                                      | RPM/speed/gear ramp and loop plausibly (idle → shift points → redline), no frozen values           |
| L1-3 | Page navigation                         | Trigger `next_screen_cb` (button/touch per skin)                    | Cycles through all pages in the skin, wraps back to page 0                                         |
| L1-4 | Custom skin loads                       | `make sim SKIN=path/to/skin`                                        | Skin loads without falling back to defaults; malformed skin logs a clear error instead of crashing |
| L1-5 | Render cache doesn't redundantly redraw | Inspect logs/CPU while values are static (e.g. neutral, stationary) | No repeated redraw of unchanged label text (per `render_engine`'s change-detection)                |
| L1-6 | Skin reload hotkey (F5)                 | Edit the active skin's `skin.json`, press F5 in the window          | Edits appear; still on the same skin, page 0 ([skin switching](../architecture/skin-switch.md))    |

### L2 — Simulation, real serial framing

Setup: `socat -d -d pty,raw,echo=0 pty,raw,echo=0` gives two linked ptys
(e.g. `/dev/pts/3` and `/dev/pts/4`). Run `make sim SERIAL=/dev/pts/3` and
write hand-built frames to `/dev/pts/4` (a small script or `printf`/`xxd`),
**or** replay a real recording with
`tools/telemetry_replay session.trec /dev/pts/4` once one exists (see
"Recording & replay" above) — prefer the recording once you have one, since
it's real data and doesn't need hand-built frames.

| ID   | Description                 | Steps                                                                                                                 | Expected result                                                                                                                                                                                                                 |
| ---- | --------------------------- | --------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| L2-1 | Valid frame per packet type | Send one well-formed frame each for powertrain(0x01), session(0x02), electronics(0x03), tyres(0x04), session_id(0x05) | Corresponding UI fields update correctly                                                                                                                                                                                        |
| L2-2 | Heartbeat                   | Send `0xFE` zero-length frame                                                                                         | Consumed without error, no field changes                                                                                                                                                                                        |
| L2-3 | Bad CRC rejected            | Send a frame with the last byte corrupted                                                                             | Packet dropped, parser recovers and correctly parses the next valid frame (doesn't get stuck)                                                                                                                                   |
| L2-4 | Garbage before sync bytes   | Send random bytes, then a valid frame                                                                                 | Parser resyncs on `0xAA 0x55` and parses the valid frame                                                                                                                                                                        |
| L2-5 | Split/partial frame         | Send a valid frame's bytes with artificial delay/chunking mid-frame                                                   | Parser reassembles correctly (byte-at-a-time state machine should tolerate this)                                                                                                                                                |
| L2-6 | Max payload                 | Send a frame at `TELEMETRY_MAX_PAYLOAD` (64B)                                                                         | Parsed without buffer overrun (verify no ASAN/crash if built with `-DASAN=ON`)                                                                                                                                                  |
| L2-7 | Rapid interleaved types     | Send all 5 types + heartbeat back-to-back at high rate (~60Hz)                                                        | All fields update independently, no cross-contamination between packet types                                                                                                                                                    |
| L2-8 | Stream stops (silence)      | Stop sending mid-session                                                                                              | Document actual behavior — labels currently have **no defined staleness/timeout handling** in `telemetry_consumer`, so confirm whether values freeze at last known state (expected today) rather than assuming a timeout exists |

### L3 — Exporter → serial (real ACC session)

Prerequisite: ACC running, in a session (on track or in replay), with shared
memory enabled (ACC does this automatically once a session is active). Run the
exporter as `telemetry_exporter --game acc` (omitting `--game` autodetects
whichever sim is already running).

| ID   | Description                                   | Steps                                                                                  | Expected result                                                                                                                                                                                                                        |
| ---- | --------------------------------------------- | -------------------------------------------------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| L3-1 | Exporter connects to ACC                      | Start exporter with ACC session active                                                 | `ACCProvider::Connect()` succeeds, no connection-refused loop in logs                                                                                                                                                                  |
| L3-2 | Exporter handles ACC not running              | Start exporter before launching ACC                                                    | Fails gracefully / retries, no crash. Note ACC can only attach at `Connect()` time, so it will keep waiting rather than pick the session up mid-run (iRacing does re-attach — see L3i-2)                                               |
| L3-3 | All packet types produced                     | Drive a lap, watch the bridged serial stream (sim `--serial` or a serial monitor)      | Powertrain, session, electronics and tyres observed every tick, session_id about once a second. Heartbeat is deliberately not sent: it only carries meaning when nothing else is flowing, and something always is                      |
| L3-4 | Track/car identification (`page file static`) | Load into a session with a specific track/car                                          | `telemetry_session_id_t.track_name` / `car_model` match the actual session (regression check for the recent page-file-static feature, commits #35/#36)                                                                                 |
| L3-5 | Normalized field mapping sanity               | Compare in-game HUD (speed, gear, RPM, fuel) against exported values live              | Values match within expected tolerance/units (confirms `NormalizedTelemetry` curation, commit #39)                                                                                                                                     |
| L3-6 | Session transitions                           | Pit in/out, session end, restart session                                               | Exporter keeps running without needing a manual restart; no stale/garbage packets during transition                                                                                                                                    |
| L3-7 | ACC closed mid-run                            | Close ACC while exporter is running                                                    | Exporter detects loss and either exits cleanly or recovers without crashing                                                                                                                                                            |
| L3-8 | Serial port unavailable                       | Start exporter with the configured COM port missing/in use                             | Clear failure, no silent hang                                                                                                                                                                                                          |
| L3-9 | Recording captures a real session             | `telemetry_exporter --record session.trec` while driving a few laps, no board attached | `session.trec` is created and grows during the drive; header starts with `TREC`; replaying it (`tools/telemetry_replay session.trec /dev/pts/X --fast`) into `make sim SERIAL=/dev/pts/Y` reproduces the same values seen live in L3-5 |
| L3-10 | ACC mappings and no-value fields              | Cycle the lights, drive a lap ahead of and behind the best, fit wet tyres, start a new session | Headlights bit follows the light switch; oil temp and total laps show `--`; last and best lap show `-:--.---` until the first lap; delta matches the HUD's, sign included; compound reads 0 on dry and 1 on wet; total cars is the grid size and does not drop when a car goes to the garage |

### L3i — Exporter → serial (real iRacing session)

Prerequisite: iRacing running and in a session. Run the exporter as
`telemetry_exporter --game iracing`.

Unlike ACC, iRacing's variable set depends on the car, so the same build reads
different fields for different cars. That makes L3i-3 the load-bearing case:
run it for at least two cars, one with adjustable ABS/TC (a GT3) and one
without (a Skip Barber). L0-2/L0-3 already cover the decoding and the unit
conversions, so what's left here is what only a live sim can show.

| ID    | Description                           | Steps                                                                  | Expected result                                                                                                                                                                                                                  |
| ----- | ------------------------------------- | ---------------------------------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| L3i-1 | Exporter connects to iRacing          | Start exporter with a session loaded                                   | `IRacingProvider::Connect()` succeeds; console shows `Connected to iRacing!`                                                                                                                                                     |
| L3i-2 | Attaches late                         | Start the exporter first, then launch iRacing and load a session       | Picks the session up on its own within a second or so; no restart needed                                                                                                                                                         |
| L3i-3 | Variable table per car                | `telemetry_exporter --dump-vars` for a GT3 and for a Skip Barber       | Both list `RPM`/`Speed`/`Gear`/`FuelLevel`/`LFpressure`/`LFtempCM`/`LapDeltaToSessionBestLap`. `dcABS`/`dcTractionControl` appear only on the car that has them; on the other, `abs_level`/`tc_level` read 0 rather than garbage |
| L3i-4 | Field mapping against the in-game HUD | Compare speed, gear, RPM, fuel, tyre pressures live                    | Speed in km/h (a value ~3.6× low means the m/s conversion was lost); neutral reads gear 0, reverse −1; pressures 20–35 psi (150–240 means the kPa conversion was lost)                                                           |
| L3i-5 | Session identity                      | Load a known track/car                                                 | `track_name` / `car_model` match; `session_type` follows practice → qualify → race across the weekend without restarting the exporter                                                                                            |
| L3i-6 | Fields iRacing doesn't publish        | Watch the electronics/tyres pages                                      | `brake_temp` reads `--` and the sector times `-:--.---`; `tc_working`, `starter_engaged` and `headlights_on` stay 0 (flag bits 4, 1, 5). Never garbage, never stale values from another field                                    |
| L3i-7 | Garage / menu transitions             | Leave for the garage, pause, return to track                           | Exporter stays alive, logs one "Waiting for iRacing telemetry…" per transition rather than per frame, resumes on its own                                                                                                         |
| L3i-8 | iRacing closed mid-run                | Close the sim while the exporter runs                                  | Frozen tick counter is detected (~5 s), mapping dropped; relaunching iRacing reconnects without restarting the exporter                                                                                                          |
| L3i-9 | Recording captures a real session     | `telemetry_exporter --game iracing --record iracing.trec` for 2–3 laps | All five packet types (`0x01`–`0x05`) present in the file; replaying into `make sim` shows track, car, pressures and delta populated, none frozen at zero                                                                        |

### L4 — Full hardware E2E

Prerequisite: ESP32-S3 board flashed with the firmware under test, connected
via USB-UART to the Windows machine running the exporter, ACC session active.

| ID   | Description                           | Steps                                                          | Expected result                                                                                                                |
| ---- | ------------------------------------- | -------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------ |
| L4-1 | Cold boot to dashboard                | Power on board with exporter already running                   | LCD boots, connects, and starts showing live telemetry within a few seconds                                                    |
| L4-2 | Live values match in-game HUD         | Drive a few laps, compare LCD against ACC's own HUD            | RPM, gear, speed, fuel, temps all track correctly with no visible lag                                                          |
| L4-3 | Page navigation on hardware           | Use the physical button/touch (GT911) to cycle pages           | Same behavior as L1-3, confirmed on real touch/IO-expander hardware                                                            |
| L4-4 | Electronics/tyres pages               | Navigate to any skin pages bound to electronics/tyres fields   | ABS/TC levels, brake temps, tyre pressures/temps update live                                                                   |
| L4-5 | Cable disconnect/reconnect            | Unplug USB-UART mid-session, replug                            | Board doesn't crash/hang; telemetry resumes updating after reconnect (bounded by L2-8's known no-timeout caveat)               |
| L4-6 | Exporter restart mid-session          | Restart the exporter process without touching the board        | Board recovers once exporter reconnects and resumes sending                                                                    |
| L4-7 | Soak / long-session stability         | Run a 30–60 min continuous session (practice/race)             | No crash, no watchdog reset, no visible memory growth (heap stats via `idf.py monitor` if available), display stays responsive |
| L4-8 | SD card skin load alongside telemetry | Boot with a custom skin on SD card while telemetry is live     | Skin loads correctly and telemetry still binds to the custom widgets                                                           |
| L4-9 | Power-cycle recovery                  | Power-cycle the board mid-session (ACC still running)          | Board comes back up and telemetry resumes without needing exporter/game restart                                                |

### L4s — Skin switching on hardware

How the switch works: [architecture/skin-switch.md](../architecture/skin-switch.md).

Setup: `tools/make_hwtest_skins.ps1 -Destination <sd>:\skins` writes `test_skin`,
`dark` (valid, two pages, a 230 KB font and an image), `broken` (invalid JSON) and
`halfbroken` (a missing font). Commands go through the exporter console (`skin <name>`,
`reload`, `page <n>`, `backlight off`) or the GUI. Below, `default` stands for
whichever skin is active at the start.

The dash logs on UART0, which is also its telemetry port: the exporter, its console and
its GUI all hold that port, and `idf.py monitor` cannot open it at the same time. Until a
harness owns the port, sends the commands and reads the log (the planned HIL tests),
check the outcomes on screen and treat the "logged" parts as unverified. L4s-13 and
L4s-15 need the switch log line, so they are `BLOCKED`. L4s-14 can be timed with a
stopwatch instead; say so in the report.

| ID     | Given                                            | When                                       | Expected result                                                                                                     |
| ------ | ------------------------------------------------ | ------------------------------------------ | ------------------------------------------------------------------------------------------------------------------- |
| L4s-1  | `default` active, `dark` valid on SD             | `skin dark`                                | Backlight off, then on showing `dark`, page 0, with current values. `dark` is persisted (`.active`).                |
| L4s-2  | `default` active                                 | `skin nope` (no such dir)                  | Warning logged. `default` stays with no flicker. `.active` unchanged.                                               |
| L4s-3  | `default` active                                 | `skin broken`                              | Same as L4s-2: rejected at staging.                                                                                 |
| L4s-4  | `default` active                                 | `skin halfbroken`                          | Brief blackout, then `default` is back (rollback). Error logged. `.active` unchanged.                               |
| L4s-5  | As L4s-4, SD card pulled mid-switch              | `skin halfbroken`                          | Rollback fails: error screen with a reason. After reinserting, `skin default` recovers.                             |
| L4s-6  | `default` active                                 | `skin ../../etc`                           | Rejected by name validation. Nothing touched.                                                                       |
| L4s-7  | `default` active, on page 2                      | `skin dark` and `page 1` back to back      | Ends on `dark`, page 1.                                                                                             |
| L4s-8  | `dark` active                                    | `skin dark`                                | No-op, logged. No backlight flash.                                                                                  |
| L4s-9  | `.active` names a skin deleted from the SD       | Boot                                       | Falls back to the configured default, then the first valid skin, then the error screen.                             |
| L4s-10 | No SD card                                       | Boot                                       | Error screen "No SD card". Reinserting needs a reboot (no hot-mount).                                               |
| L4s-11 | Backlight turned off by the host                 | `skin dark`                                | Switch completes and the backlight stays off.                                                                       |
| L4s-12 | Telemetry streaming at full rate                 | `skin dark`, `skin default`                | No persistent tearing or shift after the switch.                                                                    |
| L4s-13 | Monitor attached                                 | 50 × `skin dark` / `skin default`          | PSRAM free and largest free block in the switch log line stabilise.                                                 |
| L4s-14 | —                                                | `skin dark` (the largest test skin)        | Done in under 3 s (log duration).                                                                                   |
| L4s-15 | Monitor attached                                 | Any switch                                 | The switch log line shows result, duration and heap before/after.                                                   |

## 3. Reporting

Use [`docs/test-reports/TEMPLATE.md`](../test-reports/TEMPLATE.md) for each
session. Copy it to `docs/test-reports/YYYY-MM-DD-<short-label>.md`
(e.g. `2026-07-12-post-normalized-fields.md`), fill in the header and the
table rows for whichever levels/test IDs you ran, and commit it. Keeping
these as plain files in the repo means `git log docs/test-reports/` doubles
as a test history you can diff against firmware/exporter commits.

Don't try to run the whole catalog every time — pick the levels relevant to
what changed (e.g. a `render_engine` change only needs L0+L1; a protocol
struct change needs L0 through L3 at minimum; anything touching UART/firmware
needs L4 before it's considered done).
