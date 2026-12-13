/**
 * @file license_port.h
 * @brief The board's side of the device certificate check (#162): the chip's
 *        factory MAC, the compiled-in keys and the mbedTLS verifier wired into
 *        libs/license. app_main runs it once at boot through
 *        license_port_boot_start()/_wait() (#164); #163 reads the result from
 *        DEVICE_INFO.
 */

#ifndef LICENSE_PORT_H
#define LICENSE_PORT_H

#include "esp_err.h"
#include "license.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief The chip's factory MAC, from eFuse BLOCK1 (esp_efuse_mac_get_default()).
 *        It is read-only. esp_read_mac() is not used: software can change the
 *        base MAC it starts from, which would let a copied flash claim another
 *        board's MAC.
 */
esp_err_t license_port_device_mac(uint8_t mac[LICENSE_MAC_SIZE]);

/**
 * @brief license_check() for this chip: the factory MAC, license_trusted_keys()
 *        and license_mbedtls_verify(). A MAC that cannot be read gives
 *        LICENSE_VERIFY_ERROR and a zeroed out. Runs mbedTLS, so call it from a
 *        task with a stack of 8 KB, never from app_main.
 */
license_result_t license_port_check(const uint8_t *cert, size_t cert_len, license_fields_t *out);

/** Start license_port_check(@p cert, @p cert_len) in an 8 KB worker on core 1 and
 *  return at once. @p cert must stay valid until license_port_boot_wait().
 *  NULL or 0 starts nothing: the result is LICENSE_MISSING. Call once. */
void license_port_boot_start(const uint8_t *cert, size_t cert_len);

/** Wait up to 2 s for it. LICENSE_VERIFY_ERROR if the worker did not start or
 *  did not finish in time, or if called without a start. */
license_result_t license_port_boot_wait(void);

/**
 * @brief Bench-only (FW_LICENSE_SELFTEST, see license_selftest.c): run the golden
 *        vectors through mbedTLS in a worker task, wait for it, and return. The
 *        worker goes on logging the summary line every 10 s.
 */
void license_selftest_run(void);

#ifdef __cplusplus
}
#endif

#endif /* LICENSE_PORT_H */
