/**
 * @file telemetry_consumer.c
 * @brief Byte-level state-machine parser for serial telemetry packets.
 *
 * Platform abstraction:
 *   - ESP32 (ESP_PLATFORM): uses FreeRTOS semaphores and esp_log.
 *   - Desktop / simulation: uses POSIX pthread_mutex and printf.
 */

#include "telemetry_consumer.h"
#include "telemetry_protocol.h"
#include <stdlib.h>
#include <string.h>

/* ── Platform abstraction ─────────────────────────────────────────────── */

#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
static const char *TELEM_TAG = "TELEM";
#define TELEM_LOGE(tag, fmt, ...) ESP_LOGE(tag, fmt, ##__VA_ARGS__)

typedef SemaphoreHandle_t platform_mutex_t;
#define MUTEX_CREATE() xSemaphoreCreateMutex()
#define MUTEX_LOCK(m) (xSemaphoreTake((m), portMAX_DELAY) == pdTRUE)
#define MUTEX_UNLOCK(m) xSemaphoreGive((m))

#else /* Desktop / simulation */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#define TELEM_TAG "TELEM"
#define TELEM_LOGE(tag, fmt, ...) fprintf(stderr, "[E][%s] " fmt "\n", tag, ##__VA_ARGS__)

typedef pthread_mutex_t *platform_mutex_t;

static inline platform_mutex_t mutex_create_desktop(void) {
	pthread_mutex_t *m = malloc(sizeof(pthread_mutex_t));
	if (m)
		pthread_mutex_init(m, NULL);
	return m;
}
#define MUTEX_CREATE() mutex_create_desktop()
#define MUTEX_LOCK(m) ((m) != NULL && pthread_mutex_lock(m) == 0)
#define MUTEX_UNLOCK(m) pthread_mutex_unlock(m)

#endif /* ESP_PLATFORM */

/* Enable CRC debugging */
#define TELEMETRY_DEBUG_CRC 1

/* ── Parser states ────────────────────────────────────────────────────── */

typedef enum {
	STATE_WAIT_START_1,
	STATE_WAIT_START_2,
	STATE_WAIT_TYPE,
	STATE_WAIT_LENGTH,
	STATE_READING_PAYLOAD,
	STATE_WAIT_CRC,
} parser_state_t;

/* ── Internal context ─────────────────────────────────────────────────── */

typedef struct {
	/* State machine */
	parser_state_t state;
	telemetry_raw_packet_t pkt;
	uint8_t payload_idx;

	/* Decoded data */
	telemetry_snapshot_t snapshot;

	/* "New data" flags — set when data arrives, cleared on read */
	bool new_dashboard;
	bool new_timing;
} consumer_ctx_t;

static consumer_ctx_t ctx;
static platform_mutex_t ctx_mutex = NULL;

/* ── Forward declarations (private) ──────────────────────────────────── */

static telemetry_status_t process_packet(const telemetry_raw_packet_t *pkt);

/* ── Public API ───────────────────────────────────────────────────────── */

void telemetry_consumer_init(void) {
	memset(&ctx, 0, sizeof(ctx));
	ctx.state = STATE_WAIT_START_1;

	/* Create mutex if not already created */
	if (ctx_mutex == NULL) {
		ctx_mutex = MUTEX_CREATE();
	}
}

telemetry_status_t telemetry_consumer_feed_byte(uint8_t byte) {
	switch (ctx.state) {

	/* ── Sync word ───────────────────────────────────────────────────── */
	case STATE_WAIT_START_1:
		if (byte == TELEMETRY_START_BYTE_1) {
			ctx.state = STATE_WAIT_START_2;
		}
		return TELEM_OK;

	case STATE_WAIT_START_2:
		if (byte == TELEMETRY_START_BYTE_2) {
			ctx.state = STATE_WAIT_TYPE;
		} else if (byte == TELEMETRY_START_BYTE_1) {
			/* Stay in START_2 — handles consecutive 0xAA bytes */
		} else {
			ctx.state = STATE_WAIT_START_1;
		}
		return TELEM_OK;

	/* ── Header fields ───────────────────────────────────────────────── */
	case STATE_WAIT_TYPE:
		ctx.pkt.type = byte;
		ctx.state = STATE_WAIT_LENGTH;
		return TELEM_OK;

	case STATE_WAIT_LENGTH:
		if (byte > TELEMETRY_MAX_PAYLOAD) {
			ctx.state = STATE_WAIT_START_1;
			ctx.snapshot.packets_errors++;
			return TELEM_ERR_OVERFLOW;
		}
		ctx.pkt.length = byte;
		ctx.payload_idx = 0;

		if (byte == 0) {
			/* Zero-length payload (e.g. heartbeat) → go straight to CRC */
			ctx.state = STATE_WAIT_CRC;
		} else {
			ctx.state = STATE_READING_PAYLOAD;
		}
		return TELEM_OK;

	/* ── Payload accumulation ────────────────────────────────────────── */
	case STATE_READING_PAYLOAD:
		ctx.pkt.payload[ctx.payload_idx++] = byte;
		if (ctx.payload_idx >= ctx.pkt.length) {
			ctx.state = STATE_WAIT_CRC;
		}
		return TELEM_OK;

	/* ── CRC validation & dispatch ───────────────────────────────────── */
	case STATE_WAIT_CRC: {
		ctx.pkt.crc = byte;
		ctx.state = STATE_WAIT_START_1; /* Always reset after CRC */

		/* Build the buffer that was CRC'd: TYPE + LENGTH + PAYLOAD */
		uint8_t crc_buf[2 + TELEMETRY_MAX_PAYLOAD];
		crc_buf[0] = ctx.pkt.type;
		crc_buf[1] = ctx.pkt.length;
		if (ctx.pkt.length > 0) {
			memcpy(&crc_buf[2], ctx.pkt.payload, ctx.pkt.length);
		}

		uint8_t expected_crc = telemetry_crc8(crc_buf, 2 + ctx.pkt.length);
		if (expected_crc != ctx.pkt.crc) {
			ctx.snapshot.packets_errors++;

#ifdef TELEMETRY_DEBUG_CRC
			TELEM_LOGE(TELEM_TAG, "CRC fail: type=0x%02X len=%d rx=0x%02X calc=0x%02X", ctx.pkt.type, ctx.pkt.length,
					   ctx.pkt.crc, expected_crc);
#endif

			return TELEM_ERR_CRC;
		}

		return process_packet(&ctx.pkt);
	}

	default:
		ctx.state = STATE_WAIT_START_1;
		return TELEM_OK;
	}
}

/* ── "New data" checks ────────────────────────────────────────────────── */

bool telemetry_consumer_has_new_dashboard(void) {
	bool result = false;
	if (MUTEX_LOCK(ctx_mutex)) {
		if (ctx.new_dashboard) {
			ctx.new_dashboard = false;
			result = true;
		}
		MUTEX_UNLOCK(ctx_mutex);
	}
	return result;
}

bool telemetry_consumer_has_new_timing(void) {
	bool result = false;
	if (MUTEX_LOCK(ctx_mutex)) {
		if (ctx.new_timing) {
			ctx.new_timing = false;
			result = true;
		}
		MUTEX_UNLOCK(ctx_mutex);
	}
	return result;
}

/* ── Getters ──────────────────────────────────────────────────────────── */

const telemetry_snapshot_t *telemetry_consumer_get_snapshot(void) {
	/* WARNING: This returns a pointer to the snapshot.
	 * The caller MUST use get_dashboard() or get_timing() instead
	 * for thread-safe access, or manually take ctx_mutex before
	 * accessing the returned pointer. */
	return &ctx.snapshot;
}

bool telemetry_consumer_get_powertrain(telemetry_powertrain_t *out) {
	if (out == NULL) {
		return false;
	}

	bool result = false;
	if (MUTEX_LOCK(ctx_mutex)) {
		if (ctx.snapshot.powertrain_valid) {
			memcpy(out, &ctx.snapshot.powertrain, sizeof(telemetry_powertrain_t));
			result = true;
		}
		MUTEX_UNLOCK(ctx_mutex);
	}
	return result;
}

bool telemetry_consumer_get_session(telemetry_session_t *out) {
	if (out == NULL) {
		return false;
	}

	bool result = false;
	if (MUTEX_LOCK(ctx_mutex)) {
		if (ctx.snapshot.session_valid) {
			memcpy(out, &ctx.snapshot.session, sizeof(telemetry_session_t));
			result = true;
		}
		MUTEX_UNLOCK(ctx_mutex);
	}
	return result;
}

bool telemetry_consumer_get_electronics(telemetry_electronics_t *out) {
	if (out == NULL) {
		return false;
	}

	bool result = false;
	if (MUTEX_LOCK(ctx_mutex)) {
		if (ctx.snapshot.electronics_valid) {
			memcpy(out, &ctx.snapshot.electronics, sizeof(telemetry_electronics_t));
			result = true;
		}
		MUTEX_UNLOCK(ctx_mutex);
	}
	return result;
}

bool telemetry_consumer_get_session_id(telemetry_session_id_t *out) {
	if (out == NULL) {
		return false;
	}
	bool result = false;
	if (MUTEX_LOCK(ctx_mutex)) {
		if (ctx.snapshot.session_id_valid) {
			memcpy(out, &ctx.snapshot.session_id, sizeof(telemetry_session_id_t));
			result = true;
		}
		MUTEX_UNLOCK(ctx_mutex);
	}
	return result;
}

bool telemetry_consumer_get_tyres(telemetry_tyres_t *out) {
	if (out == NULL)
		return false;

	bool result = false;
	if (ctx.snapshot.tyres_valid) {
		memcpy(out, &ctx.snapshot.tyres, sizeof(telemetry_tyres_t));
		result = true;
	}
	return result;
}

/* ── Private: dispatch a validated packet to the correct handler ──────── */

static telemetry_status_t process_packet(const telemetry_raw_packet_t *pkt) {
	telemetry_status_t status = TELEM_OK;

	/* Lock mutex before modifying snapshot */
	if (MUTEX_LOCK(ctx_mutex)) {
		ctx.snapshot.packets_received++;

		switch ((telemetry_packet_type_t)pkt->type) {

		case TELEM_PKT_SESSION_ID:
			if (pkt->length >= sizeof(telemetry_session_id_t)) {
				memcpy(&ctx.snapshot.session_id, pkt->payload, sizeof(telemetry_session_id_t));
				ctx.snapshot.session_id_valid = true;
				ctx.snapshot.session_id_count++;
				ctx.new_dashboard = true;
			}
			status = TELEM_PACKET_READY;
			break;
		case TELEM_PKT_TYRES:
			if (pkt->length >= sizeof(telemetry_tyres_t)) {
				memcpy(&ctx.snapshot.tyres, pkt->payload, sizeof(telemetry_tyres_t));
				ctx.snapshot.tyres_valid = true;
				ctx.snapshot.tyres_count++;
				ctx.new_dashboard = true;
			}
			status = TELEM_PACKET_READY;
			break;
		case TELEM_PKT_POWERTRAIN:
			if (pkt->length >= sizeof(telemetry_powertrain_t)) {
				memcpy(&ctx.snapshot.powertrain, pkt->payload, sizeof(telemetry_powertrain_t));
				ctx.snapshot.powertrain_valid = true;
				ctx.snapshot.powertrain_update_count++;
				ctx.new_dashboard = true;
			}
			status = TELEM_PACKET_READY;
			break;

		case TELEM_PKT_SESSION:
			if (pkt->length >= sizeof(telemetry_session_t)) {
				memcpy(&ctx.snapshot.session, pkt->payload, sizeof(telemetry_session_t));
				ctx.snapshot.session_valid = true;
				ctx.snapshot.session_update_count++;
				ctx.new_timing = true;
			}
			status = TELEM_PACKET_READY;
			break;

		case TELEM_PKT_ELECTRONICS:
			if (pkt->length >= sizeof(telemetry_electronics_t)) {
				memcpy(&ctx.snapshot.electronics, pkt->payload, sizeof(telemetry_electronics_t));
				ctx.snapshot.electronics_valid = true;
				ctx.snapshot.electronics_update_count++;
				ctx.new_dashboard = true;
			}
			status = TELEM_PACKET_READY;
			break;

		case TELEM_PKT_HEARTBEAT:
			status = TELEM_PACKET_READY;
			break;

		default:
			ctx.snapshot.packets_errors++;
			status = TELEM_ERR_UNKNOWN_TYPE;
			break;
		}

		MUTEX_UNLOCK(ctx_mutex);
	}

	return status;
}