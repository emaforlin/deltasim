# Firmware update

How the dash takes a signed firmware image over the telemetry link and installs it in
the inactive OTA slot (#124). The transfer is generic: BEGIN names a `kind`, and a
firmware image is kind 1. A skin bundle can later travel as a new kind over the same
packets. The slots, the rollback and DEVICE_INFO come from #121 and #122. The
exporter's sender is #125.

## Pieces

| Piece | Where | Job |
|---|---|---|
| XFER packets | `libs/protocol/telemetry_protocol.h` | Types, payload structs, the constants below, `telemetry_crc32()`. |
| XFER ring | `libs/telemetry/telemetry_consumer.h` | The consumer queues XFER frames raw, 32 deep, and never interprets them. |
| `fw_update` | `libs/fw_update/include/fw_update.h` | The state machine over injected sinks. It has no clock (time comes in as a parameter), no LVGL and no ESP-IDF API beyond `esp_err_t`. |
| `xfer_sha256` | `libs/fw_update/include/xfer_sha256.h` | Software SHA-256, the same code on the board and in the host tests. |
| `ENTER_UPDATE` dispatch | `libs/dash_app/dash_app.c` | Calls `dash_app_hooks_t.enter_update(user, baud)`. A NULL hook logs and ignores it. |
| Firmware | `fw/main/` | The `enter_update` hook, the update task, the `esp_ota_*` sink, the baud switch and the backlight. Only `fw/main/` calls `esp_ota_*`. |
| Sender | `tools/xfer_send.py` | pyserial sender for Linux and hardware checks. |

## Packets

Same framing as every other packet: `[0xAA 0x55][TYPE][LEN][PAYLOAD][CRC8]`, payload at
most 64 bytes, multi-byte fields little-endian.

| Type | Direction | Payload | Bytes |
|---|---|---|---|
| `SYSTEM` (0x10) + `SYS_CMD_ENTER_UPDATE` (0x08) | host → dash | `u32` baud for the transfer, 0 = stay at 115200 | 4 args |
| `XFER_BEGIN` (0x11) | host → dash | `telemetry_xfer_begin_t`: `u8 kind`, `u32 size`, `u8 sha256[32]`, `char version[16]` (NUL-padded, for the log) | 53 |
| `XFER_DATA` (0x12) | host → dash | `u32 offset` + 1..60 data bytes (`TELEM_XFER_DATA_MAX`) | 5..64 |
| `XFER_END` (0x13) | host → dash | none | 0 |
| `XFER_ABORT` (0x14) | host → dash | none | 0 |
| `XFER_ACK` (0x21) | dash → host | `telemetry_xfer_ack_t`: `u32 next_offset`, `u32 block_crc32` | 8 |
| `XFER_RESULT` (0x22) | dash → host | `telemetry_xfer_result_t`: `u8 status` (`xfer_status_t`), `i32 err` (`esp_err_t`) | 5 |

- **`block_crc32`** is CRC-32/ISO-HDLC (zlib's `crc32`) of the block just written, and 0 in
  the ACK to BEGIN. It lets the host confirm each 4 KB block as it lands.
- **`sha256`** covers all `size` bytes. It checks the transfer's integrity. The signature
  checks who built the image (see [Signed images](#signed-images-and-keys)).
- **The protocol version stays 1.0.** The XFER packets do not bump `TELEM_PROTOCOL_MINOR`
  yet. The bump waits for the exporter's update pipeline (#125), so that 1.1 means "this
  dash can be updated".

## Sequence

```mermaid
sequenceDiagram
    participant Host as host (xfer_send.py)
    participant UART as uart_task + consumer (Core 1)
    participant App as render task → dash_app (Core 0)
    participant Upd as fw_update task (Core 0)
    participant OTA as esp_ota_* (inactive slot)

    Host->>UART: SYSTEM ENTER_UPDATE(921600)
    App->>App: dispatch → enter_update hook records the request
    App->>App: after unlock: park rendering, backlight off
    Upd->>Host: RESULT READY (at 115200)
    Note over Host,UART: both sides switch to the requested baud, RX buffer 8 KB
    Host->>UART: BEGIN(kind 1, size, sha256, version)
    Upd->>OTA: begin (esp_ota_begin on the next slot)
    Upd->>Host: ACK(0, 0)
    loop every chunk, at most 2 blocks unacknowledged
        Host->>UART: DATA(offset, ≤60 B)
        UART->>Upd: XFER ring
        Upd->>OTA: write, once per full 4 KB block
        Upd->>Host: ACK(next offset, CRC-32 of the block)
    end
    Host->>UART: END
    Upd->>OTA: end (image header + signature)
    Upd->>Upd: SHA-256 == BEGIN's sha256
    Upd->>OTA: set_boot (esp_ota_set_boot_partition)
    Upd->>Host: RESULT OK
    Upd->>Upd: reboot 500 ms later
```

1. **ENTER_UPDATE.** The consumer queues it like any system command. The render loop
   dispatches it through `dash_app`, under the LVGL lock, so the hook only records the
   request. The render loop parks after the unlock. `fw_update_start()` sends RESULT
   `READY` at 115200, then both sides switch to the requested baud. The sender uses
   921600 by default.
2. **BEGIN.** `fw_update` looks up the sink for `kind` and checks `size` against the
   sink's capacity (the slot size). It then calls `begin`, `esp_ota_begin()` on the next
   update partition, and answers `ACK(0, 0)`.
3. **DATA.** A chunk at the expected offset is appended to the current 4 KB block. When
   the block is full, or the object is complete, `write` (`esp_ota_write()`) runs once
   and the dash sends `ACK(next_offset, CRC-32 of that block)`. A chunk can straddle two
   blocks, because 4096 is not a multiple of 60. The dash handles chunks at other offsets
   as follows:
   - **Below the expected offset:** a repeat. The dash drops it, sends nothing and changes
     nothing.
   - **Above the expected offset:** a gap. The dash drops it and sends one ACK with the
     expected offset, once per gap. The host resends from there.
   - **Past BEGIN's `size`:** a protocol error.
4. **END.** All `size` bytes must be in. Then the dash calls `end` (`esp_ota_end()`, which
   checks the image header and the signature), compares the SHA-256 and calls `set_boot`
   (`esp_ota_set_boot_partition()`). On success it sends RESULT `OK` and reboots 500 ms
   later.
5. **The new image boots `PENDING_VERIFY`** and marks itself valid 10 s after boot
   (`fw/main/main.c`). If it never gets there, the bootloader rolls back to the old slot.
   DEVICE_INFO then reports the new version and slot.

## States

```
IDLE --start--> PREPARE --BEGIN--> RECEIVING --END--> VERIFYING --> DONE
                   \__________________\___________________\-------> ABORT
```

| State | Entered by | Frames |
|---|---|---|
| `FW_UPDATE_IDLE` | `fw_update_init()` | All ignored: not in update mode. |
| `FW_UPDATE_PREPARE` | `fw_update_start()`, from any state; RESULT `READY` sent | BEGIN opens the sink; ABORT aborts; DATA or END is a protocol error. |
| `FW_UPDATE_RECEIVING` | an accepted BEGIN | DATA, END, ABORT. A second BEGIN aborts with `XFER_ERR_RESTARTED`. |
| `FW_UPDATE_VERIFYING` | END with every byte in | Transient: `end`, the SHA-256, `set_boot`. |
| `FW_UPDATE_DONE` | `set_boot` succeeded; RESULT `OK` sent | All ignored. The firmware reboots. |
| `FW_UPDATE_ABORT` | any failure; RESULT with the reason sent | All ignored. The firmware resumes; `fw_update_start()` begins again. |

## Failures

Every failure, ABORT or timeout ends in `FW_UPDATE_ABORT` the same way:
- `abort` (`esp_ota_abort()`) runs if `begin` succeeded.
- The dash sends RESULT with the status.
- `set_boot` is never called on this path. The boot slot does not change.
- The firmware goes back to 115200, restores the display and resumes rendering.

| `xfer_status_t` | Value | When | `err` |
|---|---|---|---|
| `XFER_OK` | 0 | Installed; the dash reboots into it | 0 |
| `XFER_READY` | 1 | Update mode entered (the answer to ENTER_UPDATE) | 0 |
| `XFER_ERR_SHA256` | 2 | The received bytes do not hash to BEGIN's `sha256` | 0 |
| `XFER_ERR_SHORT` | 3 | END before `size` bytes arrived | 0 |
| `XFER_ERR_TOO_LARGE` | 4 | `size` is over the slot; the slot is never opened | 0 |
| `XFER_ERR_RESTARTED` | 5 | A new BEGIN mid-transfer; the host starts again from ENTER_UPDATE | 0 |
| `XFER_ERR_ABORTED` | 6 | The host sent ABORT | 0 |
| `XFER_ERR_TIMEOUT` | 7 | 3 s without an XFER frame | 0 |
| `XFER_ERR_FLASH` | 8 | `begin`, `write` or `set_boot` failed | its `esp_err_t` |
| `XFER_ERR_IMAGE` | 9 | `end` rejected the image: bad header, or a signature from another key | its `esp_err_t` |
| `XFER_ERR_PROTOCOL` | 10 | A malformed request: unknown kind, size 0, short payload, DATA or END before BEGIN, data past `size`, bad baud | 0 |

## Timeouts, block size and window

| Constant | Value | Meaning |
|---|---|---|
| `TELEM_XFER_TIMEOUT_MS` | 3000 | In PREPARE or RECEIVING, this long since the last XFER frame (or since `fw_update_start()`) aborts with `XFER_ERR_TIMEOUT`. A pulled cable ends here. |
| `TELEM_XFER_BLOCK_SIZE` | 4096 | Bytes per `esp_ota_write()` and per ACK. The last block is shorter. |
| `TELEM_XFER_WINDOW_BLOCKS` | 2 | Blocks the host may send before the first of them is acknowledged. |
| `TELEM_XFER_DATA_MAX` | 60 | Data bytes per DATA frame: the 64-byte payload cap minus the offset. |
| `TELEM_XFER_QUEUE_DEPTH` | 32 | XFER frames the consumer holds. A full ring drops the newest frame and counts it in `xfer_dropped`, and the next ACK shows the host where to resume. |

- **The timeout is checked by `fw_update_tick()`**, which the update task calls between
  frames with the current time in milliseconds. The difference is unsigned, so a clock
  wrap does not trip it.
- **Line time.** At 921600 baud a DATA frame carries 60 bytes in 66, about 83 KB/s of image.
  A 750 KB image takes about 9 s of line time, against the 30 s budget. At 115200 the same
  image takes about 70 s.

## Baud switch

- ENTER_UPDATE carries the baud. 0 keeps 115200.
- The dash answers RESULT `READY` at 115200 and only then switches. The host switches once
  it has read `READY`.
- Entering update mode reinstalls the UART driver with an 8 KB RX buffer, against 512
  bytes in normal mode, so a window in flight survives while the update task writes a
  block.
- After `OK` the dash reboots and comes up at 115200. After an abort it reinstalls the
  driver at 115200 with the normal buffer before rendering resumes.

## Display during an update (firmware)

An erase or a write to flash suspends the cache. XIP from PSRAM is off
(`fw/sdkconfig.defaults`), and the RGB panel streams its framebuffer from PSRAM, so the
panel tears or desyncs while the flash is busy. The update therefore uses the same
mitigation as a skin switch ([skin switching](skin-switch.md#display-during-a-switch-firmware)):

- **Rendering is parked** for the whole update mode. The update task runs on Core 0 in
  its place, and LVGL draws nothing.
- **The backlight is off** from ENTER_UPDATE until the dash reboots or aborts.
- **After an abort**, the panel is resynced (`waveshare_rgb_lcd_restart()`) and the
  backlight returns to its previous state. A backlight the host turned off stays off.
  Rendering is back within 5 s of the failure.

## Signed images and keys

- **Signature check on update only.** `fw/sdkconfig.defaults` enables
  `CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT`, `CONFIG_SECURE_SIGNED_APPS_RSA_SCHEME` and
  `CONFIG_SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT`. `esp_ota_end()` checks the new
  image's signature, and a failure ends in `XFER_ERR_IMAGE`.
- **Nothing is burned into eFuses**, and the bootloader does not verify at boot. A cable
  flash (`idf.py flash`) still boots any image. Only the update path checks signatures.
- **A board accepts only updates signed with the key of the image it is running.**
  Moving a board to a different key takes one cable flash with an image signed by the
  new key.
- **Key policy.**
  - **The signing key** is `fw/keys/signing_key.pem`. It is gitignored and never
    committed.
  - **Each machine generates its own** once:
    `espsecure.py generate_signing_key --version 2 --scheme rsa3072 fw/keys/signing_key.pem`.
  - **The CI PR build** generates a throwaway key.
  - **Releases** are signed with the production key (#126).

## Simulation

The simulation passes no `enter_update` hook. ENTER_UPDATE is logged and ignored, and the
dash keeps rendering. Nothing drains the XFER ring there: once it fills, new frames are
dropped and counted in `xfer_dropped`.

## Decisions

| Decision | Instead of | Why |
|---|---|---|
| The consumer queues XFER frames raw; an update task drains them | parse and write flash in the UART task | A flash write would stall the task that feeds the byte parser. |
| One generic transfer with a `kind` and a sink per kind | a firmware-only protocol | A skin bundle later is a new kind and a new sink, not a second state machine. Supersedes #95's transport. |
| 4 KB blocks, one ACK per block, a window of 2 | an ACK per chunk | The block matches the flash sector. The window keeps the line busy while the dash writes the previous block. |
| Time passed into `fw_update` | reading a clock | The timeout tests run with no clock and no sleeps. |
| Software SHA-256 in the library | mbedTLS / the SHA peripheral | One code path on the board and in the host tests. Hashing 700 KB costs tens of milliseconds against seconds of transfer. |
| Signed on update, no Secure Boot | Secure Boot V2 with eFuses | No irreversible eFuse burns, and a cable flash keeps working on development boards. |
| Backlight off, rendering parked | keep rendering during the update | Flash erases and writes suspend the cache the RGB panel needs. |

## Tests

- Host, no LVGL:
  - `tests/protocol/test_xfer_protocol.c`: types, payload layouts, status values,
    CRC-32.
  - `tests/telemetry/test_telemetry_xfer_queue.c`: the ring keeps order and copies
    frames raw, and a full ring drops new frames.
  - `tests/fw_update/test_xfer_sha256.c`: the FIPS 180-2 vectors and split updates.
  - `tests/fw_update/test_fw_update.c`: the state machine over a RAM fake sink:
    - an in-order image, an ACK per block, repeated and out-of-order chunks;
    - every abort, sink errors and malformed frames, none of which calls `set_boot`.
  - `tests/dash_app/test_dash_app.c`: ENTER_UPDATE calls the hook once with its baud,
    and is ignored without one.
- Hardware, with `tools/xfer_send.py`:
  - **A signed image** installs in under 30 s at 921600 while a 60 Hz replay runs. The
    dash then boots the other slot.
  - **Three failures leave the old image as the boot slot**, with the dash back at
    115200 and rendering within 5 s: a pulled cable, a corrupted byte and an image signed
    with another key.
