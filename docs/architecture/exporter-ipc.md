# The exporter's IPC mode (`--ipc`)

`telemetry_exporter --ipc` lets another program drive the exporter: it starts it as a
child process, writes one JSON object per line to its stdin and reads one JSON object
per line from its stdout. It is a private contract with `companion/`: a change to the
messages and to its one consumer is one commit. No other program should rely on it, and
`protocol` in `hello` is 1.

The messages are `telemetry_exporter/app/ipc/ipc_protocol.{h,cpp}`, what they do is
`ipc_server.{h,cpp}` (both portable, tested on the host), and `ipc_main.cpp` connects
them to Windows.

## Starting

```
telemetry_exporter --ipc [--update-url <base>]
```

`--ipc` must be the first argument. Anything else that is not `--update-url <base>` is
not fatal: it arrives as an error `log` event. The exporter loads the GUI's
`exporter.json`, says `hello`, and waits. It does not start streaming, check for
firmware or download anything until told to: the parent reads `autostart_streaming`
and sends `start` itself.

`exporter.json` is shared with `telemetry_exporter_gui`, and each rewrites the whole
file when it saves, so the two must not edit it at once.

## Lines

UTF-8, ending in `\n` (`\r\n` is accepted on input). An input line is at most 65536
bytes without its end. Blank lines are ignored, and a last line without `\n` counts
when stdin closes. Output is always valid UTF-8: any other byte (a game's string, a
path) goes out as U+FFFD.

The parent must keep reading stdout. The session's thread never writes to it, so a
parent that stops reading delays the events but never stalls a transfer; the main
thread blocks, though, and takes no commands meanwhile.

## Commands

`{"cmd":"<name>", ...}`, with an optional `"id"` (a whole number, 0 to 2147483647).
Members a command does not use are ignored. Every non-blank line gets exactly one
answer, in order:

- `{"event":"reply","cmd":"start","id":7}`, plus the data named below. A reply means
  "accepted"; what happens afterwards comes in the other events.
- `{"event":"error","cmd":"start","id":7,"code":"start_failed","message":"..."}`. `cmd`
  and `id` are left out when they could not be read. The process keeps running.

| `cmd` | Members | Does | Errors besides `quitting` |
|---|---|---|---|
| `start` | | Starts the session with the saved settings; restarts it if it runs. `record_path` is used only with `record_enabled`. With the port `"auto"`, a missing dash is not a `start_failed`: the session looks for it. | `busy`, `bad_settings` (recording on, no file), `start_failed` (the last error the session logged) |
| `stop` | | Stops the session. Fine when stopped. | `busy` |
| `send` | `line` (string) | One console line, `update-fw <file>` included. A skin sent this way joins `recent_skins`, is saved and gives a `settings` event. | `bad_line` (also for an empty line and `help`), `not_running`, `busy`, `no_file` |
| `get_settings` | | Reply has `"settings"`: the document of `exporter.json`. | |
| `set_settings` | `settings` (object) | Changes only the members given, saves, and replies with the full `"settings"`. `bindings` merges member by member; any other member is replaced whole. All or nothing: one unusable or unknown member changes nothing. New bindings apply at once, the rest at the next `start`. | `bad_settings`, `save_failed` (the change stays in memory) |
| `list_ports` | | Reply has `"ports":[{"port":"COM5","description":"USB-SERIAL CH340 (COM5)"}]`. | |
| `list_joysticks` | | Reply has `"joysticks":[{"id":0,"name":"..."}]`. | |
| `capture` | `target`: `"key"` or `"button"` | Waits for the next press, then sends `captured`. Changes no setting. A new capture ends the previous one as cancelled. | |
| `cancel_capture` | | Ends it as cancelled. Fine when none runs. | |
| `check_firmware` | | Looks up the published firmware. Can be repeated. | `busy`, `updates_off` (`check_updates` is false) |
| `download_firmware` | | Downloads and verifies the published firmware and keeps it in memory. | `busy`, `no_update` (nothing published is known) |
| `install_firmware` | | Installs it, downloading it first if needed. Only when an update is offered, which is checked again when the download ends (`result` `not_started` if not). | `busy`, `not_running` (the dash's port is not open), `telemetry_live`, `no_update` (the message says why) |
| `cancel` | | Ends the transfer (`XFER_ABORT`), or else the download. | `nothing_to_cancel` |
| `quit` | | Same as closing stdin. | |

Errors that are about the line itself: `bad_json` (not a JSON object), `bad_command`
(`cmd` missing or not a string, a member missing or of the wrong type, a bad `id`),
`unknown_command`, `line_too_long` (once per line; the rest of it is dropped).

`busy` means that an install is queued or being sent, and for the commands that would
start one, also that the dash is testing the last image. The three firmware commands are
busy too while a check or a download runs, and `send` with `update-fw` while the download
of an `install_firmware` runs. `start` and `stop` are busy only while an install is
queued or being sent.

## Events

| `event` | When | Members |
|---|---|---|
| `hello` | first line, once | `protocol` (1, this message set), `dash_protocol` (`"1.1"`) |
| `state` | after `hello` and on every change | `running`, `serial` (`off`, `searching`, `open`, `lost`), `port` (`"COM5"` or null), `game` (the provider's name or null), `live`, `recording`, `dash` |
| `telemetry` | at most every 100 ms, only while new frames arrive | `fps`, `track`, `car`, `car_id`, `gear` (-1 reverse, 0 neutral), `rpm`, `speed` (km/h), `fuel` (l), `lap`, `total_laps`, `position`, `total_cars`, `lap_time_ms`, `last_lap_time_ms`, `best_lap_time_ms`, `water_temp` |
| `log` | each line the GUI's log would show | `level` (`info`, `error`), `text` |
| `settings` | the exporter changed them itself (a skin sent) | `settings` |
| `captured` | a capture ended | `target`, then `key` (`"F9"`), or `button` and `joystick`, or `cancelled: true` |
| `firmware` | after `hello` and on every change | `phase`, `offer`, `error` |
| `progress` | while sending, when it moves | `acked`, `total` |
| `result` | see below | `outcome`, `version`, `message`, `may_be_installed` |

- With the port `"auto"`, `serial` is `searching` while no dash is held, the first time
  and after a loss, with `port` and `dash` null; it is never `lost`.
- `dash` is null while there is no answer yet, `{"fw":"0.1.0","protocol":"1.1"}` when
  known, and `{"fw":null,"protocol":null}` for a dash that never answered (pre-1.0).
- A telemetry value the game does not have is null: a non-finite float, a time <= 0 or
  over `TELEM_TIME_MAX_MS`, a `total_laps` or `position` <= 0, an empty string. Speed,
  fuel and temperature are rounded to one decimal, `fps` to a whole number.
- `phase` is the first that applies: `testing` (the new image's self-test), `sending`,
  `downloading`, `downloaded`, `checking`, `checked`, `unchecked`.
- `offer` is null without a usable manifest. Otherwise it is
  `{"version","action","message"}`, with `action` one of `none`, `update`,
  `needs_newer_exporter`, `cable`, `unknown_dash`, or `no_dash` (empty message) while no
  dash is connected or it has not answered. So `checked` with a null offer means the
  check failed; the log says why.
- `error` is the last download's failure, or null.
- `result`: every accepted install (`install_firmware`, or `send` with `update-fw`) ends
  in exactly one of `not_started`, `failed`, `cancelled` or `accepted`. After
  `accepted`, `installed` or `not_installed` follows within about 30 s, unless the
  session is stopped first. `version` is `""` when unknown. With `may_be_installed` true
  the dash has the whole image and may still install it, so a UI must not say that it
  kept its firmware.
- The dash's own `ESP_LOG` lines are not sent, as in the GUI.

## Ending

Stdin closing, or `quit`, means quit:

- A download is dropped (`cancelled`, if it was to be installed).
- An install that is queued or being sent runs to its `result`; then the process exits 0.
  It does not wait for the self-test: the dash does that alone.
- A command already answered with a `reply` to `send` is handed to the session first.
- Meanwhile only `cancel` is obeyed; any other command answers `quitting`. After stdin
  closed no further line arrives, so a transfer can only be cancelled after a `quit`.
- Otherwise the process exits at once.

## Threads

| Thread | Does |
|---|---|
| session worker (`SessionRunner`) | ticks the session every 16 ms, a transfer included |
| updater (`FirmwareUpdater`) | one check or download at a time |
| reader | blocked in `_read()` on stdin; hands the bytes to the main thread |
| main | runs the commands and writes every line, every 16 ms |

The reader cannot be interrupted, so the process ends with `_exit()` after stopping the
session.

## Known limit

A file path in `send` `update-fw` or in `record_path` with characters outside the
system's code page can't be opened: the files are opened with the narrow C API.

## Example

`>` is what the parent writes.

```text
{"event":"hello","protocol":1,"dash_protocol":"1.1"}
{"event":"log","level":"info","text":"Settings: C:\\Users\\me\\AppData\\Roaming\\SimRacingDash\\exporter.json"}
{"event":"state","running":false,"serial":"off","port":null,"game":null,"live":false,"recording":false,"dash":null}
{"event":"firmware","phase":"unchecked","offer":null,"error":null}
> {"cmd":"set_settings","id":1,"settings":{"port":"COM5"}}
{"event":"reply","cmd":"set_settings","id":1,"settings":{"version":1,"port":"COM5", ...}}
> {"cmd":"start","id":2}
{"event":"reply","cmd":"start","id":2}
{"event":"state","running":true,"serial":"open","port":"COM5","game":"iRacing","live":false,"recording":false,"dash":null}
> {"cmd":"fly","id":3}
{"event":"error","cmd":"fly","id":3,"code":"unknown_command","message":"there is no command 'fly'"}
> {"cmd":"quit"}
{"event":"reply","cmd":"quit"}
```

## Decisions

| Decision | Why, and what was not done |
|---|---|
| One answer per command, with an optional `id` | Answering only with state changes would not say which command failed. |
| The server polls copies of the session's and the updater's status | Callbacks from their threads would have to write, or lock against the writer; a slow parent would then stall a transfer. |
| File descriptor 1 is pointed at stderr before anything else runs | Every line on stdout is a message by construction, not because each print in the program was checked. |
| `cancel` is obeyed while quitting | A parent that sent `quit` and changed its mind can still stop a transfer. |
