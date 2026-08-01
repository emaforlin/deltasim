# End-to-End Test Plan

Validates the full data path — game → telemetry exporter → serial link → dashboard —
before treating the project as release-ready. Organized as a pyramid: each level
reuses the setup of the level below it and adds one more real component, so a
failure at level N can usually be narrowed down by re-running level N-1.

```
Game (ACC)
  └─▶ IGameProvider::Poll()            [telemetry_exporter, Windows]
        └─▶ TelemetryProvider::Tick()  poll → curate → pack → send
              └─▶ Serial (COM port)
                    └─▶ UART                              [ESP32-S3 firmware]
                          └─▶ telemetry_consumer (parser)
                                └─▶ render_engine ──▶ LVGL labels on the RGB LCD
```

`simulation/` mirrors the firmware's consumer + render_engine + skin_engine on
desktop (SDL2), and can ingest either synthetic data or a real serial stream —
that's what makes levels L1/L2 possible without hardware.

## 1. Test levels

| Level | Components exercised | Machine(s) needed | Command |
|---|---|---|---|
| L0 | Host unit tests: `telemetry_consumer`, `render_formatters`, `skin_parser`/`skin_assets` | any (Linux/macOS) | `make test` |
| L1 | Simulation + built-in synthetic telemetry generator | Linux/macOS | `make config && make build && make sim` |
| L2 | Simulation + real serial framing (no exporter) | Linux/macOS + `socat` | `make sim SERIAL=/dev/pts/N` |
| L3 | Exporter (real ACC) → virtual serial → Simulation | Windows (exporter+ACC) + Linux/macOS (sim), or both on Windows via `com0com` | `make config-exporter && make build-exporter` |
| L4 | Exporter (real ACC) → USB-UART cable → real ESP32-S3 hardware | Windows (exporter+ACC) + ESP32-S3 board | `idf.py -p /dev/ttyUSB0 flash monitor` |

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
captures every packet it builds (`Recorder`, in `telemetry_exporter/recorder/`)
independent of whether `Serial` is connected — so you can record a real ACC
session just by driving with the exporter running, no board required. The
recording is a plain file: an 8-byte header (`"TREC"` + version) followed by
`(timestamp_ms, length, raw_framed_packet_bytes)` entries — see the format
comment in `recorder.cpp`.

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
behavior, ACC-not-running handling, and session-transition edge cases (L3-2,
L3-6, L3-7, L3-8) only exist while ACC's own session lifecycle is live and
can't be captured after the fact. Recording mainly attacks the "need ACC
running every time" cost of L3-3/L3-4/L3-5 and gives L2 a realistic,
non-synthetic data source.

## 2. Test case catalog

Status values used when reporting: `PASS`, `FAIL`, `BLOCKED` (couldn't run —
say why), `SKIP` (deliberately not run this session).

### L0 — Host unit tests

| ID | Description | Expected result |
|---|---|---|
| L0-1 | `make test` runs clean | All Unity suites pass, ctest exits 0 |

### L1 — Simulation, synthetic data (no serial)

| ID | Description | Steps | Expected result |
|---|---|---|---|
| L1-1 | Default skin boots | `make sim` | SDL window opens at configured resolution, default skin renders, no LVGL/log errors |
| L1-2 | Synthetic drive cycle updates labels | Watch for ~30s | RPM/speed/gear ramp and loop plausibly (idle → shift points → redline), no frozen values |
| L1-3 | Screen navigation | Trigger `next_screen_cb` (button/touch per skin) | Cycles through all screens in the skin, wraps back to screen 0 |
| L1-4 | Custom skin loads | `make sim SKIN=path/to/skin` | Skin loads without falling back to defaults; malformed skin logs a clear error instead of crashing |
| L1-5 | Render cache doesn't redundantly redraw | Inspect logs/CPU while values are static (e.g. neutral, stationary) | No repeated redraw of unchanged label text (per `render_engine`'s change-detection) |

### L2 — Simulation, real serial framing

Setup: `socat -d -d pty,raw,echo=0 pty,raw,echo=0` gives two linked ptys
(e.g. `/dev/pts/3` and `/dev/pts/4`). Run `make sim SERIAL=/dev/pts/3` and
write hand-built frames to `/dev/pts/4` (a small script or `printf`/`xxd`),
**or** replay a real recording with
`tools/telemetry_replay session.trec /dev/pts/4` once one exists (see
"Recording & replay" above) — prefer the recording once you have one, since
it's real data and doesn't need hand-built frames.

| ID | Description | Steps | Expected result |
|---|---|---|---|
| L2-1 | Valid frame per packet type | Send one well-formed frame each for powertrain(0x01), session(0x02), electronics(0x03), tyres(0x04), session_id(0x05) | Corresponding UI fields update correctly |
| L2-2 | Heartbeat | Send `0xFE` zero-length frame | Consumed without error, no field changes |
| L2-3 | Bad CRC rejected | Send a frame with the last byte corrupted | Packet dropped, parser recovers and correctly parses the next valid frame (doesn't get stuck) |
| L2-4 | Garbage before sync bytes | Send random bytes, then a valid frame | Parser resyncs on `0xAA 0x55` and parses the valid frame |
| L2-5 | Split/partial frame | Send a valid frame's bytes with artificial delay/chunking mid-frame | Parser reassembles correctly (byte-at-a-time state machine should tolerate this) |
| L2-6 | Max payload | Send a frame at `TELEMETRY_MAX_PAYLOAD` (64B) | Parsed without buffer overrun (verify no ASAN/crash if built with `-DASAN=ON`) |
| L2-7 | Rapid interleaved types | Send all 5 types + heartbeat back-to-back at high rate (~60Hz) | All fields update independently, no cross-contamination between packet types |
| L2-8 | Stream stops (silence) | Stop sending mid-session | Document actual behavior — labels currently have **no defined staleness/timeout handling** in `telemetry_consumer`, so confirm whether values freeze at last known state (expected today) rather than assuming a timeout exists |

### L3 — Exporter → serial (real ACC session)

Prerequisite: ACC running, in a session (on track or in replay), with shared
memory enabled (ACC does this automatically once a session is active).

| ID | Description | Steps | Expected result |
|---|---|---|---|
| L3-1 | Exporter connects to ACC | Start exporter with ACC session active | `ACCProvider::Connect()` succeeds, no connection-refused loop in logs |
| L3-2 | Exporter handles ACC not running | Start exporter before launching ACC | Fails gracefully / retries, no crash |
| L3-3 | All packet types produced | Drive a lap, watch the bridged serial stream (sim `--serial` or a serial monitor) | Powertrain, session, electronics, tyres, session_id, heartbeat all observed within one lap — **currently expected to FAIL**: `TelemetryProvider::Tick()` only builds/sends powertrain, session, and electronics; `BuildTyresPacket`/`BuildSessionIdPacket`/`BuildHeartbeatPacket` exist in `telemetry_packer` but are never called. File as a bug rather than treating it as a test setup issue. |
| L3-4 | Track/car identification (`page file static`) | Load into a session with a specific track/car | `telemetry_session_id_t.track_name` / `car_mode` match the actual session (regression check for the recent page-file-static feature, commits #35/#36) |
| L3-5 | Normalized field mapping sanity | Compare in-game HUD (speed, gear, RPM, fuel) against exported values live | Values match within expected tolerance/units (confirms `NormalizedTelemetry` curation, commit #39) |
| L3-6 | Session transitions | Pit in/out, session end, restart session | Exporter keeps running without needing a manual restart; no stale/garbage packets during transition |
| L3-7 | ACC closed mid-run | Close ACC while exporter is running | Exporter detects loss and either exits cleanly or recovers without crashing |
| L3-8 | Serial port unavailable | Start exporter with the configured COM port missing/in use | Clear failure, no silent hang |
| L3-9 | Recording captures a real session | `telemetry_exporter --record session.trec` while driving a few laps, no board attached | `session.trec` is created and grows during the drive; header starts with `TREC`; replaying it (`tools/telemetry_replay session.trec /dev/pts/X --fast`) into `make sim SERIAL=/dev/pts/Y` reproduces the same values seen live in L3-5 |

### L4 — Full hardware E2E

Prerequisite: ESP32-S3 board flashed with the firmware under test, connected
via USB-UART to the Windows machine running the exporter, ACC session active.

| ID | Description | Steps | Expected result |
|---|---|---|---|
| L4-1 | Cold boot to dashboard | Power on board with exporter already running | LCD boots, connects, and starts showing live telemetry within a few seconds |
| L4-2 | Live values match in-game HUD | Drive a few laps, compare LCD against ACC's own HUD | RPM, gear, speed, fuel, temps all track correctly with no visible lag |
| L4-3 | Screen navigation on hardware | Use the physical button/touch (GT911) to cycle screens | Same behavior as L1-3, confirmed on real touch/IO-expander hardware |
| L4-4 | Electronics/tyres screens | Navigate to any skin screens bound to electronics/tyres fields | ABS/TC levels, brake temps, tyre pressures/temps update live |
| L4-5 | Cable disconnect/reconnect | Unplug USB-UART mid-session, replug | Board doesn't crash/hang; telemetry resumes updating after reconnect (bounded by L2-8's known no-timeout caveat) |
| L4-6 | Exporter restart mid-session | Restart the exporter process without touching the board | Board recovers once exporter reconnects and resumes sending |
| L4-7 | Soak / long-session stability | Run a 30–60 min continuous session (practice/race) | No crash, no watchdog reset, no visible memory growth (heap stats via `idf.py monitor` if available), display stays responsive |
| L4-8 | SD card skin load alongside telemetry | Boot with a custom skin on SD card while telemetry is live | Skin loads correctly and telemetry still binds to the custom widgets |
| L4-9 | Power-cycle recovery | Power-cycle the board mid-session (ACC still running) | Board comes back up and telemetry resumes without needing exporter/game restart |

## 3. Reporting

Use [`docs/test-reports/TEMPLATE.md`](test-reports/TEMPLATE.md) for each
session. Copy it to `docs/test-reports/YYYY-MM-DD-<short-label>.md`
(e.g. `2026-07-12-post-normalized-fields.md`), fill in the header and the
table rows for whichever levels/test IDs you ran, and commit it. Keeping
these as plain files in the repo means `git log docs/test-reports/` doubles
as a test history you can diff against firmware/exporter commits.

Don't try to run the whole catalog every time — pick the levels relevant to
what changed (e.g. a `render_engine` change only needs L0+L1; a protocol
struct change needs L0 through L3 at minimum; anything touching UART/firmware
needs L4 before it's considered done).
