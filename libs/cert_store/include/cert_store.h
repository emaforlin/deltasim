/**
 * @file cert_store.h
 * @brief Where the dash keeps its device certificate (108 bytes, #146), behind
 *        an injected backend.
 *
 * The firmware's backend is NVS (`fw/main/cert_store_nvs.c`); the tests use a RAM
 * fake. There is deliberately no erase op: an erase would delete the licence, and
 * on a hardened dash erasing `nvs_keys` makes NVS unreadable for good.
 *
 * Not thread-safe: the boot reads the store once; the update task (#165) will be
 * the only writer.
 */
#ifndef CERT_STORE_H
#define CERT_STORE_H

#ifdef ESP_PLATFORM
#include "esp_err.h"
#else
#include "esp_compat.h"
#endif
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CERT_STORE_SIZE 108u /* device certificate v1 (#146) */

typedef struct {
	/* Read the stored certificate into buf (cap bytes). ESP_OK: *len = bytes read.
	 * ESP_ERR_NOT_FOUND: none stored. ESP_ERR_INVALID_SIZE: the stored blob is
	 * larger than cap (*len = its size). Anything else: the storage failed. */
	esp_err_t (*read)(void *user, uint8_t *buf, size_t cap, size_t *len);
	/* Replace the stored certificate as one unit: a later read returns the old
	 * bytes or the new, never a mix. Writes flash: call only while the panel is
	 * not streaming (before it starts, or in update mode). */
	esp_err_t (*write)(void *user, const uint8_t *buf, size_t len);
	void *user;
} cert_store_ops_t;

typedef enum {
	CERT_STORE_OK,          /**< exactly CERT_STORE_SIZE bytes were stored */
	CERT_STORE_EMPTY,       /**< nothing is stored */
	CERT_STORE_BAD_SIZE,    /**< a blob of any other length is stored */
	CERT_STORE_UNAVAILABLE, /**< the storage did not come up, or the read failed */
} cert_store_status_t;

typedef struct {
	cert_store_ops_t ops;  /* copied */
	esp_err_t storage_err; /* ESP_OK when the storage came up and ops were given */
} cert_store_t;

/** Record the backend and the result of bringing the storage up. If @p storage_err
 *  is not ESP_OK or @p ops is NULL, the store is unavailable for the rest of the boot. */
void cert_store_init(cert_store_t *s, const cert_store_ops_t *ops, esp_err_t storage_err);

/** Load the certificate. On every status except OK, @p out is all zeros. @p err
 *  (nullable) gets the reason. */
cert_store_status_t cert_store_load(const cert_store_t *s, uint8_t out[CERT_STORE_SIZE], esp_err_t *err);

/** Replace the stored certificate. ESP_ERR_INVALID_STATE (no write call) when
 *  the store is unavailable, ESP_ERR_INVALID_ARG for a NULL @p cert. */
esp_err_t cert_store_save(const cert_store_t *s, const uint8_t cert[CERT_STORE_SIZE]);

const char *cert_store_status_name(cert_store_status_t st);

#ifdef __cplusplus
}
#endif

#endif /* CERT_STORE_H */
