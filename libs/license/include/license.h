#ifndef LICENSE_H
#define LICENSE_H

/*
 * Device certificate check (#162).
 *
 * The certificate is the 108-byte record deltasim-web issues for one board
 * (src/lib/device-certificate/README.md, #146):
 *
 *   @0   version     u8   (1)
 *   @1   key_id      u8   which trusted public key signed it
 *   @2   mac         6 B  the chip's factory MAC
 *   @8   license_id  16 B
 *   @24  user_id     16 B
 *   @40  issued_at   u32 little-endian, Unix seconds
 *   @44  signature   64 B raw r||s (big-endian, 32 B each)
 *
 * The signature is ECDSA P-256 / SHA-256 over bytes 0..43.
 *
 * license_check() runs these checks in order and returns at the first failure:
 *   0. a NULL device_mac, trust or trust->verify, or trust->keys NULL with a
 *      non-zero key_count                      -> LICENSE_INVALID_ARG
 *   1. cert NULL or cert_len 0                 -> LICENSE_MISSING
 *   2. cert_len != 108                         -> LICENSE_BAD_LENGTH
 *   3. version != 1                            -> LICENSE_UNKNOWN_VERSION
 *   4. no trusted key with the certificate's key_id (first match wins)
 *                                              -> LICENSE_UNKNOWN_KEY
 *   5. verify() says BAD                       -> LICENSE_BAD_SIGNATURE
 *      verify() says anything else but OK      -> LICENSE_VERIFY_ERROR
 *   6. the certificate's mac != device_mac     -> LICENSE_WRONG_DEVICE
 *   else LICENSE_VALID.
 * The signature is checked before the MAC: an unsigned certificate tells
 * nothing about the device. Steps 1-4 never call verify.
 *
 * The caller passes the MAC from esp_efuse_mac_get_default() (fw/main/license_port.c).
 * The library is stateless and reentrant, and does not log, allocate or read a clock.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LICENSE_CERT_SIZE 108u
#define LICENSE_SIGNED_SIZE 44u /* bytes 0..43, what the signature covers */
#define LICENSE_SIGNATURE_SIZE 64u
#define LICENSE_PUBKEY_SIZE 65u /* uncompressed P-256 point: 04 || x || y */
#define LICENSE_MAC_SIZE 6u
#define LICENSE_ID_SIZE 16u
#define LICENSE_FORMAT_VERSION 1u

typedef enum {
    LICENSE_VALID = 0,
    LICENSE_MISSING,
    LICENSE_BAD_LENGTH,
    LICENSE_UNKNOWN_VERSION,
    LICENSE_UNKNOWN_KEY,
    LICENSE_BAD_SIGNATURE,
    LICENSE_WRONG_DEVICE,
    LICENSE_VERIFY_ERROR,
    LICENSE_INVALID_ARG,
} license_result_t;

typedef struct {
    uint8_t version;
    uint8_t key_id;
    uint8_t mac[LICENSE_MAC_SIZE];
    uint8_t license_id[LICENSE_ID_SIZE];
    uint8_t user_id[LICENSE_ID_SIZE];
    uint32_t issued_at; /* Unix seconds, UTC; may exceed INT32_MAX */
} license_fields_t;

typedef struct {
    uint8_t key_id;
    uint8_t public_key[LICENSE_PUBKEY_SIZE];
} license_key_t;

typedef enum { LICENSE_VERIFY_OK = 0, LICENSE_VERIFY_BAD, LICENSE_VERIFY_FAILED } license_verify_status_t;

/* BAD: the signature does not match. FAILED: it could not be checked (bad key, no memory). */
typedef license_verify_status_t (*license_verify_fn)(const uint8_t public_key[LICENSE_PUBKEY_SIZE],
                                                     const uint8_t *message, size_t message_len,
                                                     const uint8_t signature[LICENSE_SIGNATURE_SIZE]);

typedef struct {
    const license_key_t *keys;
    size_t key_count;
    license_verify_fn verify;
} license_trust_t;

/*
 * out may be NULL. If not, it is zeroed on entry and filled only for
 * LICENSE_VALID and LICENSE_WRONG_DEVICE (both are genuine certificates).
 */
license_result_t license_check(const uint8_t *cert, size_t cert_len, const uint8_t device_mac[LICENSE_MAC_SIZE],
                               const license_trust_t *trust, license_fields_t *out);

/* The deltasim-web reason string of a result, "unknown" for a value outside the enum. */
const char *license_result_name(license_result_t result);

#ifdef __cplusplus
}
#endif

#endif /* LICENSE_H */
