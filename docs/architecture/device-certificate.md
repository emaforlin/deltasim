# Device certificate check

`libs/license` says whether a 108-byte device certificate is genuine and was issued for
this chip. It exists so later work (#161 storage, #163 lock screen, #164 report) can tell
a copied flash from the real board. Nothing calls it in the normal boot path yet, and it
burns no eFuse.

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
