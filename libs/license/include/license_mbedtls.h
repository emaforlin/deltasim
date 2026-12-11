#ifndef LICENSE_MBEDTLS_H
#define LICENSE_MBEDTLS_H

#include <stddef.h>
#include <stdint.h>

#include "license.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * The license_verify_fn for the board and the host tests: ECDSA P-256 over the
 * SHA-256 of message, with mbedTLS (ESP-IDF's on the board, a fetched v3.6.5 on
 * the desktop). signature is raw r||s. BAD only for a signature that does not
 * match; a key that is not on the curve or an mbedTLS failure is FAILED.
 */
license_verify_status_t license_mbedtls_verify(const uint8_t public_key[LICENSE_PUBKEY_SIZE], const uint8_t *message,
                                               size_t message_len, const uint8_t signature[LICENSE_SIGNATURE_SIZE]);

#ifdef __cplusplus
}
#endif

#endif /* LICENSE_MBEDTLS_H */
