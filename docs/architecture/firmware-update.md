# Firmware update

How the dash takes a firmware image over the telemetry link and installs it in
the inactive OTA slot (#124). The transfer is generic: BEGIN names a `kind`. A
firmware image is kind 1, and the device certificate is kind 2 (#165, see
[Certificate install](#certificate-install-kind-2)). A skin bundle can later travel as
a new kind over the same packets. The slots, the rollback and DEVICE_INFO come from #121 and #122. The
exporter sends an image with `update-fw <file>` (#125).

## Pieces

| Piece | Where | Job |
|---|---|---|
| XFER packets | `libs/protocol/telemetry_protocol.h` | Types, payload structs, the constants below, `telemetry_crc32()`. |
| XFER ring | `libs/telemetry/telemetry_consumer.h` | The consumer queues XFER frames raw, 32 deep, and never interprets them. `telemetry_consumer_xfer_space()` says how many still fit. |
| `fw_update` | `libs/fw_update/include/fw_update.h` | The state machine over injected sinks. It has no clock (time comes in as a parameter), no LVGL and no ESP-IDF API beyond `esp_err_t`. |
| `xfer_sha256` | `libs/fw_update/include/xfer_sha256.h` | Software SHA-256, the same code on the board and in the host tests. |
| `ENTER_UPDATE` dispatch | `libs/dash_app/dash_app.c` | Calls `dash_app_hooks_t.enter_update(user, baud)`. A NULL hook logs and ignores it. |
| `fw_update_cert_sink` | `libs/fw_update/include/fw_update_cert_sink.h` | The 108-byte RAM sink: the check at `end`, the store at `set_boot`. |
| Update mode | `fw/main/update_mode.c` | The `esp_ota_*` sink and the certificate sink, the update task on Core 0 and the accepted bauds. The only file that calls `esp_ota_begin/write/end/abort`. |
| UART0 | `fw/main/host_link.c` | `host_link_reconfigure()` (baud and RX buffer, after TX has drained) and `host_link_read()`, which never reads while the driver is reinstalled. |
| Board glue | `fw/main/main.c` | The `enter_update` hook, parking the render loop with the backlight off and the LVGL lock held, and `uart_task`'s backpressure in update mode. |
| Sender (exporter) | `telemetry_exporter/io/xfer/` | `FirmwareSender` and the image check behind the exporter's `update-fw <file>`; see [Exporter](#exporter-update-fw). |
| Sender (bench) | `tools/xfer_send.py` | pyserial sender for Linux and hardware checks; see [Sender](#sender-toolsxfer_sendpy). |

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
| `XFER_RESULT` (0x22) | dash → host | `telemetry_xfer_result_t`: `u8 status` (`xfer_status_t`), `i32 err` (`esp_err_t`, or the licence reason for a certificate) | 5 |

- **`block_crc32`** is CRC-32/ISO-HDLC (zlib's `crc32`) of the block just written, and 0 in
  the ACK to BEGIN. It lets the host confirm each 4 KB block as it lands.
- **`sha256`** covers all `size` bytes. It checks the transfer's integrity. The signature
  checks who built the image (see [Signed images](#signed-images-and-keys)).
- **The protocol version is 1.2.** 1.1 brought the XFER packets and `ENTER_UPDATE`,
  made together with the exporter's sender (#125): a dash that reports 1.1 or later
  in DEVICE_INFO can be updated over the link. Firmware built at 1.0 that already has
  update mode (#124) takes an update too; one without it never answers `READY`.
  1.2 brought kind 2, with #164's DEVICE_INFO fields. A dash at 1.2 from before #165
  answers kind 2 with `XFER_ERR_PROTOCOL`.

## Partition layout

`fw/partitions.csv` is layout 2 (#157). DEVICE_INFO reports it in `layout`
(`TELEM_DEVINFO_LAYOUT_*`).

| Region | Offset | Size | Flag | Notes |
|---|---|---|---|---|
| bootloader | 0x0 | 64 KB | | `idf.py build` fails if it does not fit below the table. A Secure Boot v2 and Flash Encryption one takes 48 KB; layout 1 had 32 KB. |
| partition table | 0x10000 | 4 KB | | `CONFIG_PARTITION_TABLE_OFFSET` |
| `nvs` | 0x11000 | 24 KB | none | NVS encrypts itself with the keys in `nvs_keys`, so it must not carry `encrypted`. |
| `otadata` | 0x17000 | 8 KB | none | ESP-IDF always encrypts it, and the app slots, on a chip with Flash Encryption. |
| `phy_init` | 0x19000 | 4 KB | none | |
| `nvs_keys` | 0x1A000 | 4 KB | `encrypted` | |
| `ota_0` | 0x20000 | 4 MB | none | Same offset as in layout 1. |
| `ota_1` | 0x420000 | 4 MB | none | Same offset as in layout 1. |
| `coredump` | 0x820000 | 64 KB | `encrypted` | Without the flag a core dump would write RAM to flash in plain text. |

0x1B000-0x20000 and 0x830000-16 MB are unallocated. On a chip without Flash Encryption,
which is every board today, the `encrypted` flag does nothing.

| `layout` | Constant | Table at | |
|---|---|---|---|
| 1 | `TELEM_DEVINFO_LAYOUT_AB_OTA` | 0x8000 | Two OTA slots (#121). |
| 2 | `TELEM_DEVINFO_LAYOUT_AB_OTA_KEYS` | 0x10000 | The same slots, plus `nvs_keys` and the larger bootloader region (#157). |

- **An update cannot change the layout.** It writes an app slot, never the table or the
  bootloader. Moving a board to another layout takes a cable flash, on an erased chip
  (README, "Build & Flash").
- **An image boots only on the layout it was built for.** The table's offset is compiled
  into the app. On another layout it finds no partitions, aborts at boot, and the
  bootloader rolls back.
- **The image says which one that is.** `fw.bin` carries a `telemetry_image_desc_t`
  (magic `DASH`, then `layout`) at byte 288, right after `esp_app_desc_t`: ESP-IDF's
  custom app descriptor, defined in `fw/main/main.c`. An image without it predates
  layout 2 and counts as layout 1.
- **Both senders compare it with DEVICE_INFO** before ENTER_UPDATE. On a mismatch, in
  either direction, they report that the dash needs a cable flash and start no transfer.
- **The tools that read the table from a board** (`otatool.py`, `parttool.py`) assume
  0x8000: pass `--partition-table-offset 0x10000`.

## Sequence

```mermaid
sequenceDiagram
    participant Host as host (exporter or xfer_send.py)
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
   dispatches it through `dash_app`, under the LVGL lock, so the hook only checks the
   request and records it. A baud the dash does not switch to gets RESULT
   `XFER_ERR_PROTOCOL` at once, and a running image that is still `PENDING_VERIFY`
   gets `XFER_ERR_FLASH` (see [Failures](#failures)); either way the dash keeps
   rendering. After the unlock the
   render loop parks and starts the update task, which clears the XFER ring and calls
   `fw_update_start()`: RESULT `READY` at 115200, then both sides switch to the
   requested baud. The sender uses 921600 by default.
2. **BEGIN.** `fw_update` looks up the sink for `kind` and checks `size` against the
   sink's capacity (the slot size). It then calls `begin`, `esp_ota_begin()` on the next
   update partition with `OTA_WITH_SEQUENTIAL_WRITES`, and answers `ACK(0, 0)`. Each
   sector is erased as its block arrives, so that ACK does not wait for a 4 MB erase.
3. **DATA.** A chunk at the expected offset is appended to the current 4 KB block. When
   the block is full, or the object is complete, `write` (`esp_ota_write()`) runs once
   and the dash sends `ACK(next_offset, CRC-32 of that block)`. A chunk can straddle two
   blocks, because 4096 is not a multiple of 60. The dash handles chunks at other offsets
   as follows:
   - **Below the expected offset:** a repeat. The dash drops it and changes nothing. If
     the repeat runs over the last acknowledged offset (`next_offset` minus the bytes
     waiting in the open block), the host is resending a block whose ACK it never got,
     and the dash sends its current ACK again. Any other repeat sends nothing. Without
     this, a lost final ACK would stall the host: every resend would be a silent repeat.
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
| `XFER_ERR_FLASH` | 8 | `begin`, `write` or `set_boot` failed; or ENTER_UPDATE while the running image is still `PENDING_VERIFY` (its first ~10 s after an update), answered at once at 115200 | its `esp_err_t`; `ESP_ERR_OTA_ROLLBACK_INVALID_STATE` (0x1506) for `PENDING_VERIFY` |
| `XFER_ERR_IMAGE` | 9 | `end` rejected the image: bad header, or, on a release, no signature from its key; for a certificate, the licence check failed | its `esp_err_t`; for a certificate, the `TELEM_LICENSE_*` reason (3-8) |
| `XFER_ERR_PROTOCOL` | 10 | A malformed request: unknown kind, size 0, short payload, DATA or END before BEGIN, data past `size`, bad baud | 0 |

## Timeouts, block size and window

| Constant | Value | Meaning |
|---|---|---|
| `TELEM_XFER_TIMEOUT_MS` | 3000 | In PREPARE or RECEIVING, this long since the last XFER frame (or since `fw_update_start()`) aborts with `XFER_ERR_TIMEOUT`. A pulled cable ends here. |
| `TELEM_XFER_BLOCK_SIZE` | 4096 | Bytes per `esp_ota_write()` and per ACK. The last block is shorter. |
| `TELEM_XFER_WINDOW_BLOCKS` | 2 | Blocks the host may send before the first of them is acknowledged. |
| `TELEM_XFER_DATA_MAX` | 60 | Data bytes per DATA frame: the 64-byte payload cap minus the offset. |
| `TELEM_XFER_QUEUE_DEPTH` | 32 | XFER frames the consumer holds. A full ring drops the newest frame and counts it in `xfer_dropped`, and the next ACK shows the host where to resume. In update mode the board does not get there (backpressure, below). |

- **The timeout is checked by `fw_update_tick()`**, which the update task calls between
  frames with the current time in milliseconds. The difference is unsigned, so a clock
  wrap does not trip it.
- **Backpressure.** The update task drains the ring every millisecond, but a block write
  holds it for tens of milliseconds, longer than the ring lasts at 921600 baud (32 frames,
  about 23 ms). In update mode `uart_task` therefore feeds the parser only while
  `telemetry_consumer_xfer_space()` has room for a whole read (5 frames). Otherwise the
  bytes wait in the 8 KB driver buffer, which holds the window in flight, and nothing is
  dropped. It also skips its 5 ms pause between reads, which at 921600 would cap it below
  the line rate.
- **The UART ISR runs from IRAM** (`CONFIG_UART_ISR_IN_IRAM` in `fw/sdkconfig.defaults`).
  A flash erase or write turns the cache off, and an ISR in flash waits until it is
  back on. The 128-byte hardware FIFO lasts about 1.4 ms at 921600 baud, so without
  this every block write would lose the bytes in flight before they reach the 8 KB
  buffer.
- **The UART ISR runs on Core 1.** The driver allocates it on the core that installs it,
  so `host_link` runs every install and reinstall from a short task pinned to Core 1,
  whichever task asks. Core 0 has the RGB panel's bounce-buffer refill ISR, which keeps
  running in update mode (only the backlight goes off): a 60 KB copy out of PSRAM about
  436 times a second, at the same low level as the UART ISR. At 921600 baud the FIFO has
  8 bytes, about 87 µs, left after its 120-byte threshold, so on Core 0 a refill
  overflowed it and the driver reset it, losing up to 128 bytes at a time. The `Stats`
  line of `UART_READ` counts these losses as `RX_OVF` (FIFO overflows) and `RX_FULL`
  (RX buffer full).
- **Line time.** At 921600 baud a DATA frame carries 60 bytes in 66, about 83 KB/s of image.
  A 750 KB image takes about 9 s of line time, against the 30 s budget. At 115200 the same
  image takes about 70 s.

## Baud switch

- ENTER_UPDATE carries the baud: 0 (stay at 115200), 115200, 230400, 460800 or 921600
  (`update_mode_accepts()`). Any other value is answered with RESULT `XFER_ERR_PROTOCOL`
  at 115200, and the dash stays out of update mode.
- **A running image still `PENDING_VERIFY` is not updated.** With rollback on,
  `esp_ota_begin()` refuses until the image's self-test marks it valid, 10 s after
  boot. The hook checks `TELEM_DEVINFO_FLAG_PENDING_VERIFY` and answers RESULT
  `XFER_ERR_FLASH` with `ESP_ERR_OTA_ROLLBACK_INVALID_STATE` at 115200 right away,
  instead of turning the backlight off and switching the baud only to fail at BEGIN.
- The dash answers RESULT `READY` at 115200 and only then switches. The host switches once
  it has read `READY`, and waits about 100 ms before BEGIN while the dash reinstalls the
  driver.
- Entering update mode reinstalls the UART driver with an 8 KB RX buffer
  (`HOST_LINK_UPDATE_RX_BUF_SIZE`), against 512 bytes in normal mode, so a window in
  flight survives while the update task writes a block. `host_link_reconfigure()` takes
  the RX mutex (so `uart_task` is between reads), then the TX mutex, and waits for the
  TX FIFO to drain, so `READY` leaves whole at the old rate. Each switch is logged with
  the baud and the buffer size.
- **The switch waits at most one read timeout (20 ms).** `host_link_read()` waits only
  for its first byte and then takes what is already buffered. `uart_read_bytes()` for
  the whole buffer would keep reading until it is full, and a stream with gaps under
  the timeout (a 60 Hz replay sharing the port) would hold the RX mutex past the host's
  100 ms settle: BEGIN would then reach a UART still at 115200 and be lost.
- After `OK` the dash reboots and comes up at 115200. After an abort it reinstalls the
  driver at 115200 with the normal buffer before rendering resumes. If even that fails
  the dash restarts, since nothing could reach it.

## Display during an update (firmware)

An erase or a write to flash suspends the cache. XIP from PSRAM is off
(`fw/sdkconfig.defaults`), and the RGB panel streams its framebuffer from PSRAM, so the
panel tears or desyncs while the flash is busy. The update therefore uses the same
mitigation as a skin switch ([skin switching](skin-switch.md#display-during-a-switch-firmware)):

- **Rendering is parked** for the whole update mode: the render task holds the LVGL
  lock and waits in `update_mode_run()` while the update task runs on Core 0 in its
  place, so LVGL draws nothing.
- **The backlight is off** from ENTER_UPDATE until the dash reboots or aborts.
- **After an abort**, the panel is resynced (`waveshare_rgb_lcd_restart()`) and the
  backlight returns to its previous state. A backlight the host turned off stays off.
  Rendering is back within 5 s of the failure.
- **`CONFIG_LCD_RGB_RESTART_IN_VSYNC` must stay off** (`fw/sdkconfig.defaults` says
  why). With it on, esp_lcd never resets the EOF count whose parity picks the bounce
  buffer to refill, and ignores the resync. The flash writes of an update lose GDMA EOF
  interrupts; about half the time an odd number is lost, and the panel came back torn
  after an abort (and after the self-test's otadata write) until a reboot. With it
  off, the self-test, three aborts, a skin reload and a boot all came back clean on
  the board, with a 60 Hz replay running. The driver bug is espressif/esp-idf#19070,
  fixed upstream in v6.1.1 and on `release/v5.5` after v5.5.6; this firmware builds
  with v5.5.3.

## Certificate install (kind 2)

A host installs the 108-byte device certificate
([device certificate](device-certificate.md)) into a running dash with the same
packets and states as a firmware image (#165). It activates a dash, or repairs its
activation, with no cable flash.

- **Sequence.** GET_INFO, ENTER_UPDATE, `READY`, BEGIN(kind 2, size, sha256, version),
  DATA, END, RESULT. A certificate is two DATA frames (60 + 48 bytes), one block and one
  ACK: `ACK(108, CRC-32)`.
- **Capacity 108** (`TELEM_XFER_CERT_SIZE`). BEGIN over it gets `XFER_ERR_TOO_LARGE`. A
  shorter object is accepted at BEGIN and refused at END with `bad_length`.
- **Order.** `end` checks the certificate against the factory MAC and the compiled-in
  keys, then `fw_update` compares the SHA-256, then `set_boot` commits it to NVS
  (`cert_store_save()`, the blob `license`/`cert`).
- **Nothing is written before `set_boot`.** The bytes wait in RAM. Every failure, ABORT
  or timeout zeroes the buffer, and the stored certificate stays as it was.
- **After `OK`** the dash reboots 500 ms later. The boot checks the stored certificate
  again, and DEVICE_INFO's `license_state` reports the result.
- **A refused certificate** ends in `XFER_ERR_IMAGE`, and `err` says why. It is never 0:
  a check that returns no reason is reported as 8.

  | `err` | Reason |
  |---|---|
  | 3 | `bad_length` |
  | 4 | `unknown_version` |
  | 5 | `unknown_key` |
  | 6 | `bad_signature` |
  | 7 | `wrong_device` |
  | 8 | `verify_error` |

  A failed NVS commit is `XFER_ERR_FLASH` with its `esp_err_t`
  (`ESP_ERR_INVALID_STATE`, 0x103, if NVS did not come up at boot).
- **The check takes about 0.2 s** of ECDSA in the update task on Core 0, whose stack is
  8 KB for mbedTLS. Rendering is parked and the backlight is off.
- **Log lines** (tag `UPDATE`; the certificate bytes are never logged):
  - `certificate check: <state> in <n> us, stack free <n>`
  - `certificate stored, crc32 <8 hex>`, or `certificate not stored: <esp_err>`
  - `certificate stored; rebooting in 500 ms`

  The CRC-32 is the one the boot's `cert: ok` line and `tools/dash_query.py` print.
- **No eFuse is involved.** This is the only way to repair the licence of a dash without
  download mode.

## Signed images and keys

There are two build profiles. Both are the same firmware; only signing differs.

| Profile | Config files, in this order | Key | A dash running it takes over XFER |
|---|---|---|---|
| Default (`idf.py build` in `fw/`) | `sdkconfig.defaults` | none | any valid image for its partition layout, signed or not |
| Release (`tools/release_fw.py build`, and the CI firmware job) | `sdkconfig.defaults`, `sdkconfig.release`, a one-line file with the key's path | required | only an image signed with the key of the image it runs |

- **Moving between them.** A dash on a default build takes an official release over XFER,
  and from then on it is a release dash. Going back to a build of your own takes a cable
  flash (`idf.py flash`): the bootloader checks nothing, so it boots any image.
- **Signature check on update only.** `fw/sdkconfig.release` enables
  `CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT`, `CONFIG_SECURE_SIGNED_APPS_RSA_SCHEME` and
  `CONFIG_SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT`. `esp_ota_end()` checks the new
  image's signature, and a failure ends in `XFER_ERR_IMAGE`.
- **Nothing is burned into eFuses**, and the bootloader does not verify at boot.
- **Building the release profile by hand**, from `fw/`, with a throwaway key. It gets its
  own build directory and `sdkconfig`: `fw/build` would keep `SDKCONFIG_DEFAULTS` in its
  CMake cache.

  ```bash
  mkdir -p build-release
  espsecure.py generate_signing_key --version 2 --scheme rsa3072 build-release/throwaway_key.pem
  echo 'CONFIG_SECURE_BOOT_SIGNING_KEY="build-release/throwaway_key.pem"' > build-release/sdkconfig.key
  idf.py -B build-release -D SDKCONFIG=build-release/sdkconfig \
    -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.release;build-release/sdkconfig.key" build
  espsecure.py verify_signature --version 2 --keyfile build-release/throwaway_key.pem build-release/fw.bin
  ```

- **The CI firmware job** builds both profiles, the release one with a throwaway key, and
  uploads no image.
- **Releases** are signed with the release key, which lives outside the repository on
  the owner's machine. Its public half is `fw/release_key.pub.pem`, and
  `tools/release_fw.py` checks every release against it. See
  [publishing-firmware.md](../guides/publishing-firmware.md).

## Sender (`tools/xfer_send.py`)

```bash
tools/xfer_send.py --port /dev/ttyUSB0 [--baud 921600] [--kind firmware|certificate]
                   [--corrupt-at OFFSET] [--stall-at OFFSET] fw/build/fw.bin
```

- **The port** opens at 115200 with RTS and DTR low, RTS first, like the exporter's
  `Serial::open()`: the board's auto-reset circuit holds the chip in reset while RTS is
  asserted alone. It is not opened exclusively, so a replay can share it.
- **The image** must start with `0xE9` and fit a 4 MB slot; the version for BEGIN comes
  from `esp_app_desc_t` (magic `0xABCD5432` at offset 32).
- **The partition layout** must be the dash's: the sender asks with GET_INFO first, and a
  mismatch, or no DEVICE_INFO within 3 s, fails before ENTER_UPDATE (see
  [Partition layout](#partition-layout)).
- **ENTER_UPDATE** goes out 3 times with one seq. No `READY` within 3 s fails.
- **DATA** chunks are 60 bytes, cut at every block boundary, so a block ends on a chunk
  and a resend from a block boundary starts on one. At most two blocks go out before the
  first is acknowledged.
- **Each ACK** is checked against the CRC-32 of the block it closes (the last block
  boundary at or below its offset).
  - A match moves the acknowledged offset forward.
  - A mismatch, or 1 s without an ACK, resends from the last acknowledged offset.
  - An ACK that repeats an offset, or stops inside a block, is a gap or the answer to a
    resend. The sender resends from that offset at once, unless the offset is inside
    what was in flight at the last rewind: those ACKs come from the rewind's own repeats,
    and following them would duplicate the rest of the transfer.
  - Five resends without progress send ABORT and fail.
- **END** waits up to 10 s for RESULT. After `OK` the sender goes back to 115200 and waits
  up to 30 s for the new image's verdict, asking with GET_INFO every 2 s.
  - A DEVICE_INFO with `PENDING_VERIFY` is not a verdict: it prints `booted <version> on
    ota_<n>, waiting for its self-test` once and keeps asking.
  - Without that flag it prints `installed <version> on ota_<n>`; with the rollback flag,
    `rolled back to <version>`.
  - After 30 s it says whether the dash was silent or still pending.
- **`--corrupt-at`** flips one byte after the SHA-256 is taken, and the expected CRC-32s
  follow the corrupted bytes, so the dash, not the sender, has to catch it.
- **`--kind certificate`** sends a [certificate](#certificate-install-kind-2):
  - the file is exactly 108 bytes, and there is no `0xE9` or partition layout check;
  - GET_INFO must answer with a 1.2 DEVICE_INFO. The sender prints the dash's MAC and
    licence state, and warns when the certificate is for another MAC, but still sends it;
  - BEGIN's version is the certificate's MAC in hex, and a refusal is printed by name
    (`XFER_ERR_IMAGE (wrong_device)`);
  - after `OK` it waits up to 30 s for the rebooted dash and prints `licence after the
    reboot: <state>`.
- **`--stall-at OFFSET`** sends the bytes below OFFSET and then nothing, like a pulled
  cable, for either kind.
- **Exit status** is 0 only on `XFER_OK` followed by `installed` (firmware) or `licence
  after the reboot: valid` (certificate), or, with `--stall-at`, on `XFER_ERR_TIMEOUT`
  within 5 s. It is 1 for a failed transfer or verdict, and 2 for a file or an argument
  the sender refuses.

## Exporter (`update-fw`)

```text
update-fw C:\path\to\fw.bin        typed into the running exporter's console
```

The same sequence and rules as `tools/xfer_send.py`, in C++, inside a running session, so
nothing has to close the COM port first.

| Piece | Where | Job |
|---|---|---|
| `CheckFirmwareImage()` | `io/xfer/firmware_image.h` | Before a byte goes out: `0xE9` at byte 0, chip id 9 (ESP32-S3) in the image header, `esp_app_desc_t` (magic `0xABCD5432`) at byte 32, at most 4 MB. Each failure has its own message. The version for BEGIN and the log comes from `esp_app_desc_t`. |
| `CheckFirmwareLayout()` | `io/xfer/firmware_image.h` | The image's [partition layout](#partition-layout) is the dash's. `FirmwareSender::Start()` refuses the image otherwise. |
| `FirmwareSender` | `io/xfer/firmware_sender.h` | ENTER_UPDATE → READY → baud switch → BEGIN → DATA with a two-block window → END → RESULT, one `Tick()` at a time, over an `XferLink` and an injected clock. Portable. |
| `ExporterSession::UpdateFirmware()` / `UpdateFirmwareImage()` | `app/session/` | Reads the file (or takes the GUI's verified download), starts the sender and drives it from `Tick()` instead of the telemetry pump. |
| `Serial::setBaud()` | `io/serial/` | `SetCommState()` with the new rate; RTS and DTR stay low. |

- **The checks run before ENTER_UPDATE**, so a wrong file never darkens the dash. The dash
  still checks the header and, on a release, the signature at END.
- **The GUI offers the published firmware** and checks the download against
  `firmware/stable.json` (size, sha256, version) before calling `UpdateFirmwareImage()`
  (#128; [the exporter's README](../../telemetry_exporter/README.md#firmware-updates-from-the-gui)).
- **The dash's layout** comes from the last DEVICE_INFO since the port opened. Without one,
  `update-fw` sends GET_INFO, says so and does not start.
- **ENTER_UPDATE** goes out 3 times with the session's next command seq, so the dash's
  (COMMAND, SEQ) dedupe never drops a second attempt. It is not recorded: a replay must not
  put a dash in update mode.
- **Ticks, not a loop.** The session ticks every 16 ms, and each tick writes at most 50 ms
  of line time (`kXferWriteBudget`: about 4.6 KB at 921600, 576 bytes at 115200). A write
  then never blocks near `Serial`'s 500 ms timeout, and the window keeps the line busy
  between ticks.
- **Timings** as the bench sender: `READY` within 3 s, 100 ms after the baud switch before
  BEGIN, its ACK within 3 s, 1 s without an ACK resends from the last acknowledged offset,
  five resends without progress send ABORT, `RESULT` within 10 s of END.
- **Every ending** puts the port back at the baud it had (115200). A failure after `READY`
  that the dash did not report itself also sends ABORT, so the dash resumes at once instead
  of after its 3 s timeout.
- **The session around it.** While the sender runs, `Tick()` does nothing else: no
  telemetry, no recording, no key bindings, and `Send()` refuses commands. The dash's log
  lines are still relayed. Progress is logged every 10 %. After the RESULT, or a failure,
  telemetry resumes at 115200; a pulled cable is `SerialState::kLost`, reopened about once
  a second.
- **After `OK`** the session waits up to 30 s for the new image's self-test (`InstallWatch`
  in `app/dash/dash_info.h`), asking with GET_INFO every 5 s.
  - A DEVICE_INFO with `TELEM_DEVINFO_FLAG_PENDING_VERIFY` is not a verdict: the image can
    still be rolled back. `tools/xfer_send.py` waits the same way.
  - Without that flag it logs `update-fw: installed <version> on ota_<n>`, or
    `update-fw: rolled back to <version>` when the rollback flag is set.
  - After 30 s it says whether the dash was silent or still pending.
  - It also sends the car's skin again, as after a reopened port.
- **A failure after END without a RESULT** (none within 10 s, a lost port, the exporter
  stopped) leaves the outcome open, because the dash has the whole image and may install
  it. `FirmwareUpdateResult::may_be_installed` marks it, and the session then does not say
  that the dash keeps its firmware.
- **`XFER_ERR_FLASH` with 0x1506** to ENTER_UPDATE is reported as the self-test still to
  pass, not as a flash error. The last install's verdict is still awaited.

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
| Releases signed on update, no Secure Boot | Secure Boot V2 with eFuses | No irreversible eFuse burns, and a cable flash keeps working on development boards. |
| Default builds unsigned | one signing key per machine | A key per machine blocked fresh clones and made dashes refuse each other's builds. |
| Backlight off, rendering parked | keep rendering during the update | Flash erases and writes suspend the cache the RGB panel needs. |
| A repeat over the last acknowledged offset re-sends the ACK | every repeat silent | A lost final ACK would otherwise stall the host. Ordinary repeats stay silent, so a resend produces one ACK, not one per chunk. |
| `uart_task` backpressure in update mode | a deeper XFER ring | The 8 KB the window needs already sits in the driver's RX buffer; a ring that deep would double it. |
| `OTA_WITH_SEQUENTIAL_WRITES` | erasing the slot in `esp_ota_begin()` | A whole-slot erase before ACK(0) takes seconds, close to the 3 s timeout. |
| The exporter's sender runs one step per session tick, with a write budget | a blocking loop inside `update-fw` | The session's thread also serves the console and, later, the GUI's status. 50 ms of line time per tick keeps every write far under `Serial`'s 500 ms timeout at any accepted baud. |
| The exporter checks the chip id and `esp_app_desc_t` before ENTER_UPDATE | leaving every check to the dash | A wrong file would otherwise park the display and fail only after the whole transfer. |
| The image carries its partition layout (`telemetry_image_desc_t`) | the sender assuming the layout it was built with | `update-fw` and `xfer_send.py` take any file, older firmware included. The sender's own version says nothing about it. |

## Tests

- Host, no LVGL:
  - `tests/protocol/test_xfer_protocol.c`: types, payload layouts, status values,
    CRC-32.
  - `tests/telemetry/test_telemetry_xfer_queue.c`: the ring keeps order and copies
    frames raw, a full ring drops new frames, and `telemetry_consumer_xfer_space()`
    counts the free slots.
  - `tests/fw_update/test_xfer_sha256.c`: the FIPS 180-2 vectors and split updates.
  - `tests/fw_update/test_fw_update.c`: the state machine over a RAM fake sink:
    - an in-order image, an ACK per block, repeated and out-of-order chunks;
    - a repeat over the last acknowledged offset, mid-transfer and at the end, which
      re-sends the ACK and writes nothing twice;
    - every abort, sink errors and malformed frames, none of which calls `set_boot`.
  - `tests/dash_app/test_dash_app.c`: ENTER_UPDATE calls the hook once with its baud,
    and is ignored without one.
  - `tests/exporter/test_firmware_image.cpp`: a good image and its version; no `0xE9`,
    another chip, no `esp_app_desc_t` and over 4 MB, each with its own message; the
    partition layout, with and without a descriptor.
  - `tests/exporter/test_firmware_sender.cpp`: `FirmwareSender` against an in-memory dash
    that runs `telemetry_consumer` and `libs/fw_update`, with a baud on each side:
    - the image arrives byte-equal, at 921600 and at 115200, and progress never decreases
      and ends at the image size;
    - a dropped ACK and a CRC-32 mismatch each resend from the last acknowledged offset,
      and a lost chunk from the dash's gap ACK;
    - five resends without progress send ABORT; a dash that never answers `READY` fails
      within 3 s; every failure leaves the link at its first baud;
    - a refused image, or one for another partition layout, writes nothing; a dash still `PENDING_VERIFY` is reported as such;
    - an update that ends after END without a RESULT is marked as maybe installed.
  - `tests/exporter/test_dash_info.cpp`: `InstallWatch` never reports `installed` on
    `PENDING_VERIFY`, reports the rollback, and gives up after 30 s.
  - `tests/exporter/test_console_commands.cpp`: `update-fw` with a path containing spaces,
    in quotes, and with no path.
- Host, Python (`python3 -m unittest discover -s tools -p 'test_*.py'`):
  - `tools/test_xfer_send.py`: after `OK` the sender never reports `installed` on
    `PENDING_VERIFY`, keeps asking, reports the rollback, and gives up after 30 s.
- Hardware, with `tools/xfer_send.py`:
  - **An image** installs in under 30 s at 921600 while a 60 Hz replay runs
    (`xfer_send.py --port <dev> fw/build/fw.bin`). The dash then boots the other slot,
    and the sender prints the version and slot from DEVICE_INFO once the self-test
    passes, and exits 0. An image built with `-DFW_SELFTEST_FORCE_FAIL=ON` makes it print
    `rolled back to <version>` and exit 1.
  - **With the exporter**, `update-fw fw/build/fw.bin` in a running CLI session pauses
    telemetry, prints progress and ends with `installed <version> on ota_<n>`; telemetry
    then resumes at 115200. A cable pulled mid-transfer prints the reason, and the session
    goes back to reopening the port about once a second. An image built with
    `-DFW_SELFTEST_FORCE_FAIL=ON` ends in `rolled back to <version>`.
  - **Three failures leave the old image as the boot slot**, with the dash back at
    115200 and rendering within 5 s. Run them at least 10 s after an install: until
    the new image's self-test passes, ENTER_UPDATE is refused with `XFER_ERR_FLASH`.
    - a pulled cable mid-transfer;
    - a corrupted byte (`--corrupt-at <offset>`), which ends in `XFER_ERR_IMAGE` or
      `XFER_ERR_SHA256`;
    - on a dash running a release-profile image, an unsigned image or one signed with
      another key, which ends in `XFER_ERR_IMAGE`.
