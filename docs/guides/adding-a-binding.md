# Adding a Binding

A binding is the key a widget names in `skin.json` (`"binding": "powertrain.rpm"`) to show one
telemetry field. This guide covers a new key end to end: from the game, through the exporter
and the wire, to the widget on the dash and the picker in the editor.

```
game ─▸ provider Poll() ─▸ NormalizedTelemetry ─▸ Curate*() ─▸ telemetry_*_t ─serial─▸
     telemetry_consumer snapshot ─▸ render_engine_update() ─▸ formatter ─▸ widget callback
```

| Layer                | File                                                | Responsibility                                   |
| -------------------- | --------------------------------------------------- | ------------------------------------------------ |
| **Normalized field** | `telemetry_exporter/common/normalized_telemetry.h`  | The game-agnostic value, in the contract's units |
| **Providers**        | `telemetry_exporter/providers/*/`                   | Read the game, write the normalized field        |
| **Wire field**       | `libs/protocol/telemetry_protocol.h`                | The packed struct the dash receives              |
| **Packer**           | `telemetry_exporter/io/packer/telemetry_packer.cpp` | Normalized → wire: types, clamps, scaling        |
| **Binding table**    | `libs/render_engine/render_formatters.c`            | Key → packet, formatter, field offset            |
| **Editor**           | `simracing-dash-editor/src/skin/bindings.ts`        | The keys the inspector offers                    |

First, decide which case you are in:

- **A. The value already travels on the wire**, but no key points at it (for example
  `brake_temp[4]` in `telemetry_electronics_t`). Start at [step 5](#5-add-the-key-to-binding_table).
- **B. The value is new**: no packet carries it today. Do every step.
- **A new on/off state** is not a new key: it is a bit of `electronics.flags`. See
  [A new flag bit](#a-new-flag-bit).

The key is the skin format's contract, owned by this repo; the editor follows. Open the issue
here, and an editor issue that depends on it.

---

## 1. Add the normalized field (case B)

Add the field to `NormalizedTelemetry`, in the block of the packet it will travel in, and give
it the contract's units: km/h, °C, psi, liters, milliseconds, `0.0`–`1.0` for pedals. Then add
its row to the field-contract table in `telemetry_exporter/providers/README.md`, and to "Fields
a given game may not have" if a game lacks it.

## 2. Fill it in every provider (case B)

Write the field in `ACCProvider::Poll` and `IRacingProvider::Poll`, **including in a game that
does not have it**. `out` is not cleared between polls, so a field you never assign goes on the
wire as whatever was in memory. Write an explicit value, and comment why.

- **ACC** reads three fixed structs (`acc_shmem.h`). Check the field's comment there: some are
  marked "not used. kept for memory alignment".
- **iRacing** looks variables up by name in `ResolveVarIds()`, and which ones exist depends on
  the car. A missing variable gives `-1` from `Find()`, and the `GetFloat`/`GetInt` default
  from then on. `--dump-vars` lists what a given car publishes.
- **Tests:** `tests/exporter/test_iracing_provider.cpp` builds a synthetic irsdk region on the
  host. ACC has no host test.

## 3. Add the wire field (case B)

Put the field in the `telemetry_*_t` struct of the packet it belongs to, and choose its type and
position with care:

- **Append it at the end of the struct.** Firmware that does not know the field yet copies the
  first `sizeof(struct)` bytes it knows and ignores the rest, so it still reads the old fields
  right, but only if their offsets did not move. The layout asserts at the end of
  `telemetry_protocol.h` fail the build when they move: update the size there after appending.
- **Shorter payloads.** Session, electronics and powertrain accept a payload down to
  `TELEM_SESSION_MIN_PAYLOAD` / `TELEM_ELECTRONICS_MIN_PAYLOAD` / `TELEM_POWERTRAIN_MIN_PAYLOAD`
  bytes, their layout before a field was appended (#107, #110), and read the fields it lacks
  as 0. An old exporter or `.trec` recording keeps driving every field it carries, and the new
  field shows 0. Where 0 is a reading, the consumer writes the field's "no value" instead, as
  it does for `fuel_used` (`TELEM_FLOAT_NONE`). Tyres and session ID need
  `length >= sizeof(struct)`: new firmware drops an old exporter's shorter packet, and every
  widget bound to that packet freezes, with no error on screen. Ship the exporter and the
  firmware together, or give that packet a minimum length too.
- **Keep the payload at 64 bytes or less** (`TELEMETRY_MAX_PAYLOAD`).
- **Use the narrowest type that holds the value.** Powertrain, session, electronics and tyres
  go out on every tick, about 60 times a second, so each added byte costs about 60 B/s. The
  four of them, framed, already use about 8.5 kB/s (142 B per tick) of the roughly 11.5 kB/s a
  115200-baud line carries.
  Session ID goes out once a second.

If no packet fits, you need a new packet type. That is a protocol change with more parts: a
`TELEM_PKT_*` value, a consumer case with its snapshot and `DIRTY_*` bit, a group in
`apply_groups()` (`render_engine.c`) and a `Build*Packet` in the pump. Write an issue for it
first.

## 4. Convert it in the packer (case B)

In the packet's `Curate*()` function, turn the normalized value into the wire type. Clamp it to
the type's range rather than letting a cast wrap: see `rpm` (clamped to 0–20000), the pedals
(`float_to_pct()`) and `delta_time_ms` (clamped to `int16_t`). `TelemetryPump::Tick()` needs no
change, because it already sends every existing packet.

---

## 5. Add the key to `binding_table[]`

One entry per key in `libs/render_engine/render_formatters.c`, in the group of its packet:

```c
{"electronics.brake_temp_fl", TELEM_PKT_ELECTRONICS, fmt_float1,
 offsetof(telemetry_electronics_t, brake_temp) + 0 * sizeof(float)},
```

- **Name.** Use `<packet>.<field>`, following the neighbours in the group: `_c`, `_pct` and
  `_kph` in powertrain, and per-corner arrays as one key per corner (`_fl`, `_fr`, `_rl`,
  `_rr`). Once a skin uses a key it can never be renamed: a skin with an unknown key logs
  `Unknown binding key` and the widget stays static.
- **Formatter.** The formatter reads the bytes at the offset as its own type, so it has to
  match the wire type exactly:

| Wire type                           | Formatter                                  | Text                           |
| ----------------------------------- | ------------------------------------------ | ------------------------------ |
| `uint8_t` / `uint16_t` / `uint32_t` | `fmt_uint8` / `fmt_uint16` / `fmt_uint32`  | integer                        |
| `int16_t`                           | `fmt_int16`                                | signed integer                 |
| `float`                             | `fmt_float0` / `fmt_float1` / `fmt_float2` | 0 (truncated), 1 or 2 decimals |
| `char[]`                            | `fmt_string`                               | text                           |
| `uint32_t` ms                       | `fmt_time`                                 | `m:ss.mmm`                     |
| `int16_t` ms                        | `fmt_delta_time`                           | `+s.mmm` / `-s.mmm`            |
| `int8_t` gear                       | `fmt_gear`                                 | `R`, `N`, `1`…                 |

- **Text length.** The text is cached in 16 bytes (`RENDER_MAX_TEXT_LEN`), so it is cut at 15
  characters.
- **Numbers for analog widgets.** `bar`, `indicator` and `led_strip` read the text back with
  `strtof()`. If the text does not start with the number (`m:ss.mmm`, `R`), those widgets get
  0 or only the leading digits.
- **A new formatter** has the signature
  `bool fmt_x(const void *d, const void *ctx, char *buf, size_t len)`, where `ctx` is the field
  offset. Declare it in `include/render_formatters.h`.

## 6. Test it

- **Lookup.** In `tests/render_engine/test_render_formatters.c`, add a lookup test like the
  existing ones: packet type, `field_offset` and formatter. Register it with `RUN_TEST` in
  `main()`. A new formatter also gets a test of its text.
- **Round trip (case B).** `tests/exporter/test_telemetry_packer.cpp` already runs the packer
  into the consumer, for commands and for the session and electronics packets. Add the new
  field to its packet's round-trip test, with a value distinct from the fields around it.
- **Run them:** `cmake --workflow --preset host-tests`, plus `idf.py build` in `fw/`, because
  `libs/` builds under both systems.

## 7. See it in the simulation

The simulation's synthetic telemetry is built in `synthetic_loop()`
(`simulation/src/telemetry_injector.c`). It fills each struct with designated initializers, so
a field it does not set reads 0. Give the field a moving value there. Then load a skin that
binds the key (`make sim SKIN=<name>`), or replay a recording: see the header of
`tools/telemetry_replay.c` and `docs/guides/e2e-test-plan.md`.

## 8. Update the docs

- **Bindings table** in [skin-widgets.md](../architecture/skin-widgets.md#bindings) (the key,
  its packet and its text) and the **binding table** in `docs/architecture/data-flow.html`.
  The `widget-docs` skill updates both: run `/widget-docs` in a Claude Code session started in
  `deltasim/`. Its hook (`.claude/hooks/widget-docs-reminder.sh`) only reminds Claude to
  run the skill, after Claude itself edits `render_formatters.c` or `telemetry_protocol.h`. It
  does not fire for edits made outside Claude, or in a session started in a parent folder.
- **`providers/README.md`** tables, for case B (step 1).

## 9. Offer it in the editor

In `simracing-dash-editor`, add the field name to its group's list in `src/skin/bindings.ts`
(`powertrainKeys`, `electronicsKeys`, …). The inspector's picker is built from those lists.
`SignalMode()` returns `DIGITAL` only for `electronics.flags`, which is what lets an indicator
use a `bitmask`. A new key that is a bitmask has to be added there too.

---

## A new flag bit

An on/off state (a light, a warning) is one bit of `electronics.flags`, read by an `indicator`
with a `bitmask`. No key and no editor change are needed:

1. Define `TELEM_FLAG_<NAME>` in `telemetry_protocol.h`. Bit 7 is free.
2. Add the `bool` to `NormalizedTelemetry` and write it in every provider (steps 1–2).
3. Set the bit in `CurateElectronics()`.
4. Add the row to the [`electronics.flags`](../architecture/skin-widgets.md#electronicsflags)
   table.

## Checklist

| Step                            | File(s)                                         |  A  |  B  |
| ------------------------------- | ----------------------------------------------- | :-: | :-: |
| Normalized field + contract row | `normalized_telemetry.h`, `providers/README.md` |     |  x  |
| Written in every provider       | `providers/acc/`, `providers/iracing/`          |     |  x  |
| Wire field, appended            | `telemetry_protocol.h`                          |     |  x  |
| Conversion and clamp            | `telemetry_packer.cpp`                          |     |  x  |
| `binding_table[]` entry         | `render_formatters.c`                           |  x  |  x  |
| Lookup test (+ round trip)      | `tests/render_engine/`, `tests/exporter/`       |  x  |  x  |
| Synthetic value                 | `simulation/src/telemetry_injector.c`           |  x  |  x  |
| Bindings table                  | `skin-widgets.md`, `data-flow.html`             |  x  |  x  |
| Picker list (+ `SignalMode`)    | editor `src/skin/bindings.ts`                   |  x  |  x  |
