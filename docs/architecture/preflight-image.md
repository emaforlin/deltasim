# Preflight image

A small diagnostic image (#166) that a customer flashes onto the board they bought, before
the product. The screen shows colour bars and a 4-digit code, the serial port says in one
line whether the board is the supported one, and nothing permanent happens to it.

It is a separate ESP-IDF project in `fw/preflight/`: its own unsigned bootloader, its own
partition table, its own `sdkconfig.defaults`. From `fw/components/` it uses the board drivers
`gpio`, `i2c`, `io_extension` and `rgb_lcd_port`, listed one by one in
`fw/preflight/CMakeLists.txt`. It uses nothing from `libs/`, `fw/main/` or LVGL. Its
`components/lvgl_port/` is a one-function stand-in that keeps `rgb_lcd_port.c` linking.

## What it checks

At boot, in this order: flash size, PSRAM, IO expander, touch controller, verdict. Only if
everything passed does it start the panel.

| Check | Passes when | `fail` name |
|---|---|---|
| Flash | physical size >= 16 MB | `flash` |
| PSRAM | octal PSRAM found, >= 8 MB | `psram` |
| IO expander | 0x24 answers on I2C and 0x38 does not | `expander` |
| Touch | 0x5D or 0x14 answers and its product id is `911` | `touch` |
| Panel | the GT911 is configured for 1024x600 (checked only when the touch passed) | `panel` |

**Why the panel is checked through the touch controller.** An RGB panel is write-only: the
chip cannot ask it anything. The only thing the serial line can say about a panel is the
resolution its GT911 is configured for, which separates this board from Waveshare's 800x480
ones. Any other panel is caught by the code: if the user does not see the code on the screen,
the panel is not the one. That is why the code exists.

**Why probing comes first.** The drivers abort when a part is missing (every transfer in
`fw/components/i2c/i2c.c` is in `ESP_ERROR_CHECK`, and so is the panel's creation). The app
probes each address with `i2c_master_probe()` first, calls `IO_EXTENSION_*` only on an
expander that is `OK`, and starts the panel only on a full pass: on an unknown board the RGB
bus pins may be wired to something else. It does not use the `touch` component, which
initialises the I2C bus a second time and aborts without a GT911; it reads two GT911
registers itself.

## The result line

Plain text on UART0 at 115200 baud, with no log prefix; ESP-IDF's default secondary console
copies it to the native USB port. It is printed once the checks are done and then every 2 s,
forever, because the reader opens the port after the reset and could miss a single line. It
ends in CR LF. ROM, bootloader and log text come before it: a reader ignores every line that
does not match.

```
PREFLIGHT v=1 result=PASS fail=none flash=16 psram=8 touch=GT911 expander=OK panel=1024x600 code=4821
PREFLIGHT v=1 result=FAIL fail=flash,psram,expander,touch flash=8 psram=0 touch=- expander=- panel=- code=-
```

```
^PREFLIGHT v=1 result=(PASS|FAIL) fail=(none|[a-z]+(?:,[a-z]+)*) flash=(\d+) psram=(\d+) touch=(GT911|-) expander=(OK|OTHER|-) panel=(\d+x\d+|-) code=(\d{4}|-)$
```

- `fail`: the failed checks, comma-separated, in the table's order; `none` on a pass.
- `flash`, `psram`: whole MB, rounded down. `flash=0`: the size could not be read.
  `psram=0`: no *octal* PSRAM; a board with quad PSRAM also reads 0.
- `expander=OTHER`: 0x24 and 0x38 both answer, the CH422G of Waveshare's 800x480 boards.
- `panel`: the resolution read from the GT911, or `-` without a GT911.
- `code`: random, 1000 to 9999, new on each boot. `-` on a failure, and then the panel is
  never started.
- `v=1` changes only if a field is removed, reordered or changes meaning.
- **If no matching line arrives within 10 s of reset, the reader treats the board as not
  compatible.**

The verdict, the line and the pattern are plain C, with no ESP-IDF include, in `fw/preflight/components/preflight_core/`
(`preflight_report.c`, `preflight_pattern.c`), tested on the host by `tests/preflight/`. The
one `printf` in `main.c` is an exception to the "never `printf`" rule on purpose: a log prefix
would become part of the line's contract.

## On the screen

Only on a pass: eight full-height bars (white, yellow, cyan, green, magenta, red, blue,
black), a white outline on the outer 4 pixels, and the code in large white digits on a black
box in the middle. The frame is drawn with the backlight off, then the scan is restarted and
the backlight lit, as in `fw/main/main.c`; `CONFIG_LCD_RGB_RESTART_IN_VSYNC` stays off or the
restart does nothing.

## What it never does

- **It never reboots by itself.** A missing part is reported; a panic prints and halts
  (`CONFIG_ESP_SYSTEM_PANIC_PRINT_HALT`).
- **It changes nothing permanent.** No eFuse is written and the app writes no flash.
  Flash mode is DIO, not QIO: QIO makes the bootloader set the flash chip's quad-enable bit,
  which can stay set.
- **It cannot be built with security options.** `fw/preflight/cmake/no_efuse_guard.cmake`
  runs when CMake configures, before any target exists, so not even the bootloader is built.
  It is an allow-list: any `CONFIG_SECURE_*`, `NVS_ENCRYPTION`, `NVS_SEC_KEY_*`, anti-rollback,
  `BOOTLOADER_EFUSE_*`, `BOOT_ROM_LOG_*` or `EFUSE_*` option that is set stops the configure,
  naming it, except the few harmless ones the file lists. A security option that a later
  ESP-IDF adds is refused too.

## Flash layout

Flashing it touches three files only:

| File | Offset |
|---|---|
| `build/bootloader/bootloader.bin` | 0x0 |
| `build/partition_table/partition-table.bin` | 0x10000 |
| `build/preflight.bin` | 0x20000 |

The table is at 0x10000 and the app at 0x20000, like the product's. With ESP-IDF's default
offsets the app would start at 0x10000 and cover the product's `nvs` and `nvs_keys`
(0x11000 to 0x1AFFF), which the factory bundle does not write.

**Keep the flash size in the image's header at 2 MB** (`CONFIG_ESPTOOLPY_FLASHSIZE_2MB`, and
`--flash_size 2MB` if you flash another way). ESP-IDF refuses a chip smaller than its header
says, and stops before `app_main`: with the product's 16 MB, an 8 MB board would report
nothing. The app reads the real size from the chip with `esp_flash_get_physical_size()`.
Missing PSRAM aborts before `app_main` too unless `CONFIG_SPIRAM_IGNORE_NOTFOUND=y`, and the
boot memory test aborts when it fails, hence `CONFIG_SPIRAM_MEMTEST=n`.

The bench flashing script does not flash this image: it accepts only the
product's files and partition table.

## The checks

`fw/preflight/test/ci.sh` builds the image and runs the three scripts. It expects ESP-IDF's
environment loaded and `qemu-system-xtensa` on `PATH`.

- `test/guard_test.py`: configures the project with a baseline and five security options (secure
  boot, flash encryption, anti-rollback, ROM log, signed apps). The baseline must configure;
  each other case must fail, name its option and leave no `build.ninja`. Nothing is built.
- `test/check_no_efuse.py <build dir>`: `nm` on `preflight.elf` and the bootloader's ELF; fails on
  a defined eFuse-burning function, and on the address of ROM's `ets_efuse_program` or
  `ets_efuse_write_key` inside the `.bin`.
- `test/qemu_test.py <build dir>`: two unsupported boards (2 MB flash, with and without octal
  PSRAM) through `idf.py qemu`, on a blank eFuse file. Each must print three identical lines,
  boot exactly once, and leave the eFuse file blank. QEMU has no GT911, expander or RGB panel:
  it never shows a PASS.

What only a board proves: the PASS line, the colours, the code, the GT911 and the 0x38 probe on
the real hardware, and the failure report on a different ESP32-S3 board.

## How to run it

```bash
cd fw/preflight
. $HOME/esp/esp-idf/export.sh
idf.py build
idf.py flash monitor          # add -p <port> if it is not found
```

After a change to `sdkconfig.defaults`, delete `fw/preflight/sdkconfig` and run
`idf.py fullclean`: an old `sdkconfig` keeps the old values. To go back to the product, flash
it as usual (`cd fw && idf.py flash`), with no erase.
