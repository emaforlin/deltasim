/**
 * @file fw_update_cert_sink.h
 * @brief The sink for TELEM_XFER_KIND_CERTIFICATE (#165): the device
 *        certificate, held in RAM until it has passed its check.
 *
 * The 108 bytes are collected in a buffer. end() runs the injected check, and
 * set_boot() hands them to the injected store, so nothing is written for a
 * certificate that was refused or whose SHA-256 did not match. abort() zeroes
 * the buffer. The firmware injects license_port_check() and cert_store_save()
 * (fw/main/update_mode.c).
 */

#ifndef FW_UPDATE_CERT_SINK_H
#define FW_UPDATE_CERT_SINK_H

#include "fw_update.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Checks the received bytes: TELEM_LICENSE_VALID, or the TELEM_LICENSE_* reason to refuse them. */
typedef uint8_t (*fw_update_cert_check_fn)(void *user, const uint8_t *cert, size_t len);
/** Stores a checked certificate as one unit. */
typedef esp_err_t (*fw_update_cert_save_fn)(void *user, const uint8_t cert[TELEM_XFER_CERT_SIZE]);

typedef struct {
	fw_update_cert_check_fn check;
	fw_update_cert_save_fn save;
	void *user; /* passed to check and save */
	uint8_t buf[TELEM_XFER_CERT_SIZE];
	size_t len;	  /* bytes received since begin */
	bool open;	  /* begin ran; abort or set_boot not yet */
	bool checked; /* end passed: set_boot may save buf */
} fw_update_cert_sink_t;

/** @brief Set up @p s with nothing received. */
void fw_update_cert_sink_init(fw_update_cert_sink_t *s, fw_update_cert_check_fn check, fw_update_cert_save_fn save,
							  void *user);

/** @brief kind TELEM_XFER_KIND_CERTIFICATE, capacity TELEM_XFER_CERT_SIZE, ops over @p s. */
fw_update_sink_t fw_update_cert_sink(fw_update_cert_sink_t *s);

#ifdef __cplusplus
}
#endif

#endif /* FW_UPDATE_CERT_SINK_H */
