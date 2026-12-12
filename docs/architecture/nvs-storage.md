# NVS storage and the device certificate

The dash keeps its device certificate (108 bytes, see `device-certificate.md`) in NVS and
reads it at every boot, after an update and after a rollback.

## The partition

The `nvs` partition (layout 2: 24 KB at 0x11000, see the table in
[firmware-update.md](firmware-update.md#partition-layout)) is outside both OTA slots. An XFER
update and a cable flash of the app do not touch it, and an update cannot change the table.

## Bring-up

`app_main` calls `nvs_flash_init()` once, right after `device_info_init()`, through
`cert_boot_load()` in `fw/main/main.c`. It runs before the RGB panel starts: NVS reads and writes
suspend the flash cache, and the panel streams from PSRAM, so a flash access while it runs tears
the picture. The same goes for every later write: only before the panel or in update mode, never
from the render task.

The firmware never erases NVS and never generates NVS keys by itself. If `nvs_flash_init()`
fails, whatever the error (including `ESP_ERR_NVS_NO_FREE_PAGES` and
`ESP_ERR_NVS_NEW_VERSION_FOUND`), it logs the error and the boot goes on with no certificate: the
partition is left as it is. The ESP-IDF example that erases NVS on those two errors must not be
used, because it would delete the licence. The CTest guard `check_no_nvs_erase`
(`tests/guards/check_no_nvs_erase.cmake`) fails the host tests if any file under `fw/` or `libs/`
calls an NVS erase or key-generation function. Comments there name those functions without the
opening parenthesis.

## Plain and encrypted

On the bench profile NVS is plain. With `CONFIG_NVS_ENCRYPTION` on (the secure profile, #158) it
is encrypted, with its keys in the `nvs_keys` partition, and the same code runs unchanged. In that
profile `nvs_flash_init()` generates new keys whenever reading `nvs_keys` fails, which makes the
old NVS unreadable for good; that risk is the secure profile's to handle.

## Namespaces

| Namespace | Key | Content | Written by |
|---|---|---|---|
| `license` | `cert` | the device certificate, one 108-byte blob; read once at boot into `fw_dash_t` | only the install over XFER (#165), in update mode |
| `espnow` | | reserved for the ESP-NOW PMK and LMK keys | nothing |

## Power cut while replacing

NVS writes the new version of a blob and only then erases the old one, and the next
`nvs_flash_init()` removes a duplicate that a power cut left. After a cut a read returns the old
certificate or the new one, never a mix. `cert_store` adds no step of its own between the two.

## The library

`libs/cert_store` is portable (no LVGL, no ESP-IDF API beyond `esp_err_t`). A `cert_store_t` is
built with `cert_store_init(s, ops, storage_err)`: `ops` is the backend (`read` and `write`, there
is deliberately no erase) and `storage_err` the result of `nvs_flash_init()`. If either is bad the
store is unavailable for the boot.

- `cert_store_load()` returns `CERT_STORE_OK`, `EMPTY`, `BAD_SIZE` or `UNAVAILABLE`, and `out` is
  all zeros on every status but `OK`. With the storage down it does not call `read`.
- `cert_store_save()` replaces the certificate; with the store unavailable it returns
  `ESP_ERR_INVALID_STATE` and does not call `write`.

The firmware's backend is `fw/main/cert_store_nvs.c`. The store is not thread-safe: boot reads it
once and the update task will be the only writer. The host tests are `tests/cert_store/`.

## Boot log

One line per boot, tag `MAIN`, before `Initializing RGB LCD...`:

- `cert: ok, 108 bytes, crc32 <8 hex digits>`: the CRC-32 over the 108 bytes, to compare two boots
  without printing the certificate.
- `cert: empty`
- `cert: bad size (ESP_ERR_INVALID_SIZE)` or `cert: unavailable (<esp_err name>)`
- `nvs: init failed (<esp_err name>), continuing with no certificate; the partition is left as it is`,
  only on failure.

## The test image

`-DFW_CERT_STORE_TEST=ON`, built in `fw/build-certtest` and never in `fw/build`, is for the
power-cut test. After the `cert:` line it logs `cert-test: read A`, `read B` or
`read neither A nor B (<status>)` (A is `byte[i] = i`, crc32 `57a724ed`; B is `0xFF - i`, crc32
`159e9b7a`), then `cert-test: replacing the certificate for 10 s, cut the power at any time`, saves
A and B alternately for 10 s, and ends with `cert-test: done, <n> saves, stored A, crc32 57a724ed`.
A failed save logs `cert-test: save <n> failed (<esp_err name>)` and stops the loop. It leaves
pattern A in NVS.
