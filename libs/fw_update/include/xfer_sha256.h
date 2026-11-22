/**
 * @file xfer_sha256.h
 * @brief Portable SHA-256 (FIPS 180-4), incremental: what fw_update checks a
 *        received object against BEGIN's sha256 with.
 *
 * Software only, on purpose: one code path on the board and in the host tests.
 * Hashing a 700 KB image costs tens of milliseconds on the ESP32-S3, against a
 * transfer of several seconds.
 */

#ifndef XFER_SHA256_H
#define XFER_SHA256_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define XFER_SHA256_LEN 32

typedef struct {
	uint32_t state[8];
	uint64_t total_len; /* bytes hashed so far */
	uint8_t block[64];
	size_t block_len; /* bytes waiting in block, 0..63 */
} xfer_sha256_t;

void xfer_sha256_init(xfer_sha256_t *ctx);

/** @param data  @p len bytes; may be NULL when @p len is 0. */
void xfer_sha256_update(xfer_sha256_t *ctx, const void *data, size_t len);

/** Writes the digest. @p ctx must be re-initialised before reuse. */
void xfer_sha256_final(xfer_sha256_t *ctx, uint8_t out[XFER_SHA256_LEN]);

#ifdef __cplusplus
}
#endif

#endif /* XFER_SHA256_H */
