/**
 * @file fw_update.h
 * @brief The receiving end of the bulk transfer (TELEM_PKT_XFER_*, #124): a
 *        state machine that writes one object into a sink, block by block,
 *        and acknowledges each block.
 *
 * Nothing here knows what the object is or where it goes. BEGIN names a kind;
 * fw_update looks it up in the sinks it was given and drives that sink's ops.
 * The firmware registers two sinks: the firmware image over esp_ota_*
 * (fw/main/), and the device certificate (fw_update_cert_sink.h) into NVS. A
 * skin bundle later is a third sink, not a second state machine.
 *
 *   IDLE --start--> PREPARE --BEGIN--> RECEIVING --END--> VERIFYING --> DONE
 *                      \__________________\___________________\-------> ABORT
 *
 * Every failure, ABORT, or TELEM_XFER_TIMEOUT_MS without an XFER frame ends in
 * ABORT: a RESULT with the reason, ops.abort if the sink was opened, and never
 * ops.set_boot. Frames in IDLE, DONE and ABORT are ignored; fw_update_start()
 * begins again. Time comes in as a parameter, so nothing here reads a clock.
 *
 * Not thread-safe: one task feeds it (the firmware's update task).
 * Design: docs/architecture/firmware-update.md.
 */

#ifndef FW_UPDATE_H
#define FW_UPDATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef ESP_PLATFORM
#include "esp_err.h"
#else
#include "esp_compat.h"
#endif

#include "telemetry_protocol.h"
#include "xfer_sha256.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Where one kind of object goes. Every op gets @c user. */
typedef struct {
	/** Open for @p size bytes (already checked against the sink's capacity). */
	esp_err_t (*begin)(void *user, uint32_t size);
	/** Append the next block: TELEM_XFER_BLOCK_SIZE bytes, fewer for the last. */
	esp_err_t (*write)(void *user, const uint8_t *data, size_t len);
	/** All bytes are in: close and validate (image header, signature). */
	esp_err_t (*end)(void *user);
	/** Discard what begin opened. Called after any failure once begin succeeded,
	 *  end included, and never after set_boot succeeded. */
	void (*abort)(void *user);
	/** Make the object the one used from the next start (the boot slot; later a
	 *  skin's .active). Called once, after end and the SHA-256 check. */
	esp_err_t (*set_boot)(void *user);
	void *user;
} fw_update_flash_ops_t;

typedef struct {
	uint8_t kind;	   /**< TELEM_XFER_KIND_* this sink takes */
	uint32_t capacity; /**< Largest size it accepts (the OTA slot's size) */
	fw_update_flash_ops_t ops;
} fw_update_sink_t;

/** Send one frame to the host (TELEM_PKT_XFER_ACK / TELEM_PKT_XFER_RESULT). */
typedef void (*fw_update_send_fn)(void *user, uint8_t type, const void *payload, uint8_t len);

typedef struct {
	const fw_update_sink_t *sinks; /**< Borrowed; must outlive the fw_update_t */
	size_t sink_count;
	fw_update_send_fn send;
	void *send_user;
} fw_update_config_t;

typedef enum {
	FW_UPDATE_IDLE,		 /**< Not in update mode: every frame is ignored */
	FW_UPDATE_PREPARE,	 /**< READY sent, waiting for BEGIN */
	FW_UPDATE_RECEIVING, /**< Sink open, taking DATA */
	FW_UPDATE_VERIFYING, /**< END received: ops.end and the SHA-256 check */
	FW_UPDATE_DONE,		 /**< RESULT OK sent; the caller reboots */
	FW_UPDATE_ABORT,	 /**< RESULT with the reason sent; the caller resumes */
} fw_update_state_t;

/** Opaque in spirit; in the header so the firmware can keep it static (4 KB+). */
typedef struct {
	fw_update_config_t cfg;
	fw_update_state_t state;
	xfer_status_t status;
	const fw_update_sink_t *sink; /* BEGIN's sink, NULL before */
	bool sink_open;				  /* begin succeeded, not yet aborted */
	uint32_t size;				  /* BEGIN's size */
	uint32_t next_offset;		  /* the next byte expected */
	uint32_t last_crc32;		  /* of the last block written, 0 before */
	bool gap_acked;				  /* an ACK already went out for the current gap */
	uint32_t last_frame_ms;		  /* time of the last XFER frame, for the timeout */
	uint8_t sha256[XFER_SHA256_LEN];
	xfer_sha256_t hash;
	size_t block_len; /* bytes waiting in block */
	uint8_t block[TELEM_XFER_BLOCK_SIZE];
} fw_update_t;

/** IDLE, with @p cfg copied. Sends nothing. */
void fw_update_init(fw_update_t *u, const fw_update_config_t *cfg);

/** Enter update mode: PREPARE, and RESULT READY to the host. From any state. */
void fw_update_start(fw_update_t *u, uint32_t now_ms);

/** One frame drained from the consumer's XFER ring (telemetry_xfer_frame_t). */
void fw_update_on_frame(fw_update_t *u, uint8_t type, const uint8_t *payload, uint8_t len, uint32_t now_ms);

/** Call often: aborts with XFER_ERR_TIMEOUT once TELEM_XFER_TIMEOUT_MS have
 *  passed since the last XFER frame (or since start) in PREPARE or RECEIVING. */
void fw_update_tick(fw_update_t *u, uint32_t now_ms);

fw_update_state_t fw_update_state(const fw_update_t *u);

/** XFER_OK in DONE, the reason in ABORT; XFER_READY while in progress. */
xfer_status_t fw_update_status(const fw_update_t *u);

#ifdef __cplusplus
}
#endif

#endif /* FW_UPDATE_H */
