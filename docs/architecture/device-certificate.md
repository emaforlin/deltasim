# Device certificate check

`libs/license` says whether a 108-byte device certificate is genuine and was issued for
this chip. It exists so later work (#161 storage, #163 lock screen, #164 report) can tell
a copied flash from the real board. The firmware runs it once at boot (#164, "At boot and
on the link" below), the result decides the [lock screen](#lock-screen-163), and it burns no
eFuse.

## Format

The certificate is deltasim-web's: see `src/lib/device-certificate/README.md` there
(#146) for the byte layout. The signature is ECDSA P-256 / SHA-256 over bytes 0–43.
`libs/license/include/license.h` has the same layout in its header comment.

## `license_check()`

`license_check(cert, cert_len, device_mac, trust, out)` returns at the first failure of:

| # | Check | Result |
|---|---|---|
| 0 | a NULL `device_mac`, `trust` or `trust->verify`; `trust->keys` NULL with a key count | `invalid_arg` |
| 1 | `cert` NULL or length 0 | `missing` |
| 2 | length is not 108 | `bad_length` |
| 3 | version is not 1 | `unknown_version` |
| 4 | no trusted key has the certificate's `key_id` | `unknown_key` |
| 5 | the verifier says the signature does not match | `bad_signature` |
| 5 | the verifier could not check it (bad key, no memory) | `verify_error` |
| 6 | the certificate's MAC is not `device_mac` | `wrong_device` |
| – | all passed | `valid` |

The signature is checked before the MAC, so an unsigned certificate tells nothing about
the device. Steps 1–4 never call the verifier, and steps 1–2 read no byte of the
certificate. `out` is zeroed on entry and filled only for `valid` and `wrong_device`, the
two results for a genuine certificate. The strings above are `license_result_name()`.

The core (`license.c`) has no crypto and no ESP-IDF call: the verifier and the MAC are
parameters. It does not log, allocate or read a clock.

## The verifier and the MAC

- `license_mbedtls_verify()` (`license_mbedtls.c`) is the verifier. It is the same source
  on the board (ESP-IDF's mbedTLS 3.6.5, hardware SHA) and in the host tests (mbedTLS
  v3.6.5 fetched by `cmake/Dependencies.cmake`, `mbedcrypto` only), so the tests run the
  verifier the board runs.
- `fw/main/license_port.c` is the firmware's entry point. It reads the MAC with
  `esp_efuse_mac_get_default()`: the factory MAC in eFuse BLOCK1, which is read-only.
  `esp_read_mac()` is not used, because software can change the base MAC it starts from,
  and a copied flash could then claim another board's MAC.
- mbedTLS's ECP needs a deep stack: run `license_port_check()` in a task with 8 KB, not
  in `app_main`.

## Trusted keys

The public keys are compiled in (`license_keys.c`) and found by `key_id`. Today there is
one, the public test key (`key_id` 0), compiled in only when
`CONFIG_LICENSE_TRUST_TEST_KEY=y`. Its private half is public: anyone can sign for it.
The option defaults to `y` and `depends on !SECURE_BOOT`, so the secure profile can never
trust it. No production key exists yet (ids 1–254 are reserved for them): with Secure Boot
on, the table is empty and every certificate gives `unknown_key` until one is added.

## Golden vectors

`tests/license/golden-vectors.json` is a verbatim copy of deltasim-web's vectors; its
`README.md` has the commit, the sha256 and how to refresh it. At configure time
`libs/license/vectors/license_vectors.cmake` turns it into a C table, for both the host
tests (`test_license_vectors`) and the board image. The host tests also flip every bit of
the valid certificate and check that none is accepted, and the licence targets run under
ASan (`sim-test-asan`) on exact-size buffers to prove no byte outside the certificate is
read.

## Board self-test image

`idf.py -B build-license-selftest -DFW_LICENSE_SELFTEST=ON build` makes a bench image that
runs the ten checks (the eight vectors, `license_port_check()` on this board, the compiled
keys) in an 8 KB worker task on core 1, before the panel starts, and logs one line,
repeated every 10 s:

```
LICENSE SELFTEST: PASS 10/10 mac=xx:xx:xx:xx:xx:xx max_verify_us=<n> stack_free=<n>
```

On a failure the line starts `LICENSE SELFTEST: FAIL <ok>/10 failed=<names>`. The image
trusts the test key: build it only in its own directory, never in `fw/build`, and never
publish it. It does not build with Secure Boot on.

The run on the bench board (an ESP32-S3 at 240 MHz, installed over XFER) logged:

```
LICENSE SELFTEST: PASS 10/10 mac=dc:b4:d9:26:90:78 max_verify_us=196758 stack_free=5664
```

One ECDSA P-256 verification costs about 196 ms (the three that verify and the three that
fail on the signature take the same time; a wrong version or key returns in 4 µs). The
worker's 8 KB stack keeps 5664 bytes free after the ten checks. A check at boot therefore
adds about 0.2 s of CPU on one core, and it must run off `app_main`'s 3584-byte stack.

## At boot and on the link (#164)

`app_main` runs the check once, after it has loaded the certificate from NVS.
`license_port_boot_start()` puts it in a worker task with an 8 KB stack on core 1, so the
ECDSA verification overlaps the I2C, LCD reset and SD card work. `license_port_boot_wait()`
joins it before the skin is chosen (#163), and so before the RGB panel starts, with a 2 s
limit. With no stored certificate no worker
starts. The result and the factory MAC go into the DEVICE_INFO built at boot, which the boot
announcement and every GET_INFO send; code that needs the licence state reads it there.

Log lines:

- `LICENSE: boot check: <result> in <n> us, stack free <n>`, only with a stored certificate.
- `MAIN: license: <state>, mac xx:xx:xx:xx:xx:xx`, once per boot, before the LCD starts.
- `MAIN: license: waited <n> ms for the boot check, <required|not required> by this build`,
  right after it: the time the join added to the boot (#163).
- `MAIN: DEVICE_CERT sent: <parts> part(s), <bytes> bytes`, on each GET_CERT.

The certificate bytes are never logged.

`license_state` (`TELEM_LICENSE_*` in `telemetry_protocol.h`, mapped by
`dash_app_license_state()`):

| Value | Name | When |
|---|---|---|
| 0 | `unknown` | never sent: what a host reads from a dash before protocol 1.2 |
| 1 | `valid` | `license_check()` passed |
| 2 | `missing` | no certificate stored |
| 3 | `bad_length` | the stored blob is not 108 bytes |
| 4 | `unknown_version` | `unknown_version` |
| 5 | `unknown_key` | `unknown_key` |
| 6 | `bad_signature` | `bad_signature` |
| 7 | `wrong_device` | `wrong_device` |
| 8 | `verify_error` | the check could not run or finish, or the MAC could not be read |
| 9 | `storage_error` | NVS did not come up, or the read failed |

`SYS_CMD_GET_CERT` (0x09) is answered with `DEVICE_CERT` (0x23) frames: `u8 part` (from 0),
`u8 parts`, then up to 62 bytes of the certificate, which the host joins in part order. A
stored certificate goes in two frames (62 and 46 bytes), whatever its licence state. With no
usable certificate the answer is one frame with `part` 0, `parts` 0 and no data. It is sent
from the copy read at boot: NVS is never read while the panel streams.
`tools/dash_query.py` asks both questions from a bench PC. The exporter asks GET_CERT after
each DEVICE_INFO that is news from a dash at protocol 1.2 or later, joins the parts with
`DashCertTracker` (`telemetry_exporter/app/dash/dash_cert.h`), discards anything that is not
108 bytes in order, and never logs, records or saves the bytes.

## Lock screen (#163)

With `CONFIG_LICENSE_REQUIRED=y` (menu "Device licence", default `n`), a dash without a
valid licence shows how to activate it instead of its skin. The bench profile leaves the
option off; the secure profile (#158) is the one that turns it on. The simulation never
locks.

`app_main` decides once per boot, before the skin is chosen, from the `license_state` of
DEVICE_INFO: any state other than `valid` locks, `verify_error` (which includes the 2 s
timeout) and `storage_error` too. It reaches `dash_app` in `dash_app_boot_opts_t.license`.
A locked boot reads nothing from the SD card and shows this text on the built-in error
screen, with or without a card:

```
This dash is not activated.

Activate it at delta.e22labs.com
MAC xx:xx:xx:xx:xx:xx
Reason: <state>
```

While locked, `dash_app_dispatch()` runs only an allow-list:

| Opcode | Locked | Why |
|---|---|---|
| `NOP` 0x00 | runs (does nothing) | harmless |
| `GET_INFO` 0x07 | runs | the host must learn the MAC and the reason to activate |
| `GET_CERT` 0x09 | runs | lets support see which certificate is stored; it is not secret |
| `ENTER_UPDATE` 0x08 | runs | the only way to install a certificate or a firmware; on a hardened dash, blocking it would brick the dash |
| `REBOOT` 0x7F | runs | runs the check again |
| `SET_SCREEN` 0x01, `CYCLE_SCREEN` 0x02, `SET_SKIN` 0x03, `RELOAD_SKIN` 0x04, `DEBUG_OVERLAY` 0x06 | refused | no skin may run |
| `SET_BACKLIGHT` 0x05 | refused | the lock screen must stay readable |
| any other opcode | refused | a new opcode stays refused until it is added to the list on purpose |

There is no unlock at runtime: a certificate installed over XFER reboots the dash, and the
next boot decides again. The self-test of a new OTA image does not change, so a locked
image passes it and is not rolled back.

Log lines:

- `DASH_APP: locked: licence <state>, no skin loaded`
- `DASH_APP: boot: lock screen shown (licence <state>)`
- `DASH_APP: system cmd 0x<op> (seq <n>) refused: dash locked (licence <state>)`

To build a locking image for a bench test, give it its own directory and its own
`SDKCONFIG`; without `-D SDKCONFIG=…` the build reads and writes `fw/sdkconfig`:

```
cd fw
printf 'CONFIG_LICENSE_REQUIRED=y\n' > /tmp/license-required.defaults
idf.py -B build-lock -D SDKCONFIG=build-lock/sdkconfig \
  -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;/tmp/license-required.defaults" build
```

## Installing one over the link (#165)

A host can send a certificate to a running dash over the XFER bulk transfer. The dash
runs the check above, stores the certificate only if it is `valid`, and reboots. The
sequence and the failure codes are in
[Firmware update, "Certificate install"](firmware-update.md#certificate-install-kind-2).
