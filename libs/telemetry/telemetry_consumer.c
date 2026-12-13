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
/* NULL check mirrors the desktop variant: xSemaphoreTake() asserts on a NULL
 * handle, so an un-init'd consumer would abort instead of failing gracefully. */
#define MUTEX_LOCK(m) ((m) != NULL && xSemaphoreTake((m), portMAX_DELAY) == pdTRUE)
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

/* ── System command queue ─────────────────────────────────────────────
 * A plain ring, statically allocated buffer guarded by the ctx_mutex the parser already
 * takes needs no new abstraction and no second lock.
 */

typedef struct {
	telemetry_command_t buf[TELEM_CMD_QUEUE_DEPTH];
	uint8_t head;  /* next write slot                    */
	uint8_t tail;  /* next read slot                     */
	uint8_t count; /* 0..TELEM_CMD_QUEUE_DEPTH           */

	struct {
		uint8_t cmd;
		uint8_t seq;
	} recent[TELEM_CMD_DEDUPE_HISTORY];
	uint8_t recent_idx; /* next write slot, wraps         */
	uint8_t recent_len; /* 0..HISTORY, saturates          */
} command_queue_t;

/* ── Bulk transfer queue ──────────────────────────────────────────────
 * The same ring, for XFER frames: no dedupe, guarded by ctx_mutex too.  */

typedef struct {
	telemetry_xfer_frame_t buf[TELEM_XFER_QUEUE_DEPTH];
	uint8_t head;  /* next write slot           */
	uint8_t tail;  /* next read slot            */
	uint8_t count; /* 0..TELEM_XFER_QUEUE_DEPTH */
} xfer_queue_t;

/* ── Internal context ─────────────────────────────────────────────────── */

typedef struct {
	/* State machine */
	parser_state_t state;
	telemetry_raw_packet_t pkt;
	uint8_t payload_idx;

	/* Decoded data */
	telemetry_snapshot_t snapshot;

	/* Dirty data*/
	uint32_t dirty;

	/* Pending system commands (events, not state — see header) */
	command_queue_t commands;

	/* Pending bulk-transfer frames, for the update task */
	xfer_queue_t xfers;
} consumer_ctx_t;

static consumer_ctx_t ctx;
static platform_mutex_t ctx_mutex = NULL;

/* ── Forward declarations (private) ──────────────────────────────────── */

static telemetry_status_t process_packet(const telemetry_raw_packet_t *pkt);
static bool copy_payload(void *dst, size_t dst_size, size_t min_len, const telemetry_raw_packet_t *pkt);
static telemetry_status_t enqueue_command(const telemetry_raw_packet_t *pkt);
static telemetry_status_t enqueue_xfer(const telemetry_raw_packet_t *pkt);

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
uint32_t telemetry_consumer_take_dirty(void) {
	uint32_t d = 0;
	if (MUTEX_LOCK(ctx_mutex)) {
		d = ctx.dirty;
		ctx.dirty = 0;
		MUTEX_UNLOCK(ctx_mutex);
	}
	return d;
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

/* ── System command queue ─────────────────────────────────────────────── */

bool telemetry_consumer_take_command(telemetry_command_t *out) {
	if (out == NULL) {
		return false;
	}

	bool result = false;
	/* Lock order at the drain site is UI lock → ctx_mutex; the parser task
	 * takes ctx_mutex and never touches the UI, so the two cannot deadlock. */
	if (MUTEX_LOCK(ctx_mutex)) {
		command_queue_t *q = &ctx.commands;
		if (q->count > 0) {
			memcpy(out, &q->buf[q->tail], sizeof(telemetry_command_t));
			q->tail = (uint8_t)((q->tail + 1) % TELEM_CMD_QUEUE_DEPTH);
			q->count--;
			result = true;
		}
		MUTEX_UNLOCK(ctx_mutex);
	}
	return result;
}

/* ── Bulk transfer queue ──────────────────────────────────────────────── */

bool telemetry_consumer_take_xfer(telemetry_xfer_frame_t *out) {
	if (out == NULL) {
		return false;
	}

	bool result = false;
	if (MUTEX_LOCK(ctx_mutex)) {
		xfer_queue_t *q = &ctx.xfers;
		if (q->count > 0) {
			memcpy(out, &q->buf[q->tail], sizeof(telemetry_xfer_frame_t));
			q->tail = (uint8_t)((q->tail + 1) % TELEM_XFER_QUEUE_DEPTH);
			q->count--;
			result = true;
		}
		MUTEX_UNLOCK(ctx_mutex);
	}
	return result;
}

void telemetry_consumer_clear_xfer(void) {
	if (MUTEX_LOCK(ctx_mutex)) {
		ctx.xfers.head = 0;
		ctx.xfers.tail = 0;
		ctx.xfers.count = 0;
		MUTEX_UNLOCK(ctx_mutex);
	}
}

uint32_t telemetry_consumer_xfer_space(void) {
	uint32_t space = 0;
	if (MUTEX_LOCK(ctx_mutex)) {
		space = (uint32_t)(TELEM_XFER_QUEUE_DEPTH - ctx.xfers.count);
		MUTEX_UNLOCK(ctx_mutex);
	}
	return space;
}

/* ── Private: dispatch a validated packet to the correct handler ──────── */

static telemetry_status_t process_packet(const telemetry_raw_packet_t *pkt) {
	telemetry_status_t status = TELEM_OK;

	/* Lock mutex before modifying snapshot */
	if (MUTEX_LOCK(ctx_mutex)) {
		ctx.snapshot.packets_received++;

		switch ((telemetry_packet_type_t)pkt->type) {

		case TELEM_PKT_POWERTRAIN:
			if (copy_payload(&ctx.snapshot.powertrain, sizeof(telemetry_powertrain_t), TELEM_POWERTRAIN_MIN_PAYLOAD,
							 pkt)) {
				/* 0 is a reading for fuel_used (nothing used yet), so a payload
				 * without it reads as no value instead. */
				if (pkt->length < offsetof(telemetry_powertrain_t, fuel_used) + sizeof(float)) {
					ctx.snapshot.powertrain.fuel_used = TELEM_FLOAT_NONE;
				}
				ctx.snapshot.powertrain_valid = true;
				ctx.snapshot.powertrain_update_count++;
				ctx.dirty |= DIRTY_POWERTRAIN;
			}
			status = TELEM_PACKET_READY;
			break;

		case TELEM_PKT_SESSION:
			if (copy_payload(&ctx.snapshot.session, sizeof(telemetry_session_t), TELEM_SESSION_MIN_PAYLOAD, pkt)) {
				ctx.snapshot.session_valid = true;
				ctx.snapshot.session_update_count++;
				ctx.dirty |= DIRTY_SESSION;
			}
			status = TELEM_PACKET_READY;
			break;

		case TELEM_PKT_ELECTRONICS:
			if (copy_payload(&ctx.snapshot.electronics, sizeof(telemetry_electronics_t), TELEM_ELECTRONICS_MIN_PAYLOAD,
							 pkt)) {
				ctx.snapshot.electronics_valid = true;
				ctx.snapshot.electronics_update_count++;
				ctx.dirty |= DIRTY_ELECTRONICS;
			}
			status = TELEM_PACKET_READY;
			break;

		case TELEM_PKT_SESSION_ID:
			if (copy_payload(&ctx.snapshot.session_id, sizeof(telemetry_session_id_t), TELEM_SESSION_ID_MIN_PAYLOAD,
							 pkt)) {
				ctx.snapshot.session_id_valid = true;
				ctx.snapshot.session_id_update_count++;
				ctx.dirty |= DIRTY_SESSION_INFO;
			}
			status = TELEM_PACKET_READY;
			break;

		case TELEM_PKT_TYRES:
			if (copy_payload(&ctx.snapshot.tyres, sizeof(telemetry_tyres_t), TELEM_TYRES_MIN_PAYLOAD, pkt)) {
				ctx.snapshot.tyres_valid = true;
				ctx.snapshot.tyres_update_count++;
				ctx.dirty |= DIRTY_TYRES;
			}
			status = TELEM_PACKET_READY;
			break;

		case TELEM_PKT_HEARTBEAT:
			status = TELEM_PACKET_READY;
			break;

		case TELEM_PKT_SYSTEM:
			/* Queued, never executed here: feed_byte() runs in the UART task,
			 * while every action a command triggers is an LVGL call that must
			 * happen on the UI thread holding the LVGL lock. */
			status = enqueue_command(pkt);
			break;

		case TELEM_PKT_XFER_BEGIN:
		case TELEM_PKT_XFER_DATA:
		case TELEM_PKT_XFER_END:
		case TELEM_PKT_XFER_ABORT:
			/* Queued for the update task: writing flash here would stall the
			 * UART task that feeds this parser. */
			status = enqueue_xfer(pkt);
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

/* ── Private: copy a payload into its snapshot slot ───────────────────── */

/* A payload shorter than the struct, down to min_len, is an older layout of the
 * same packet (see TELEM_SESSION_MIN_PAYLOAD): the fields it lacks are zeroed,
 * not left holding the previous packet's values. Bytes past the struct, from a
 * newer exporter, are ignored. The caller holds ctx_mutex. */
static bool copy_payload(void *dst, size_t dst_size, size_t min_len, const telemetry_raw_packet_t *pkt) {
	if (pkt->length < min_len) {
		return false;
	}
	size_t len = pkt->length < dst_size ? pkt->length : dst_size;
	memset(dst, 0, dst_size);
	memcpy(dst, pkt->payload, len);
	return true;
}

/* ── Private: decode and enqueue a system command ─────────────────────
 * Called from process_packet() with ctx_mutex already held. Everything here
 * is O(1) — it runs on the byte-fed parser path.
 *
 * No opcode is *interpreted* here: an unrecognised command is counted and
 * enqueued like any other, so a newer exporter stays forward-compatible and
 * this component keeps knowing nothing about LVGL or the skin engine.
 * Recognising an opcode as one this protocol revision defines is protocol-layer
 * knowledge and belongs here; deciding what it means, and whether this
 * particular build can act on it, belongs to the drain site. */

/* Exhaustive on purpose, with no default: adding a value to system_cmd_ops_t
 * trips -Wswitch here until it is listed, which is how the counter stays
 * honest. */
static bool is_known_command(uint8_t cmd) {
	switch ((system_cmd_ops_t)cmd) {
	case SYS_CMD_NOP:
	case SYS_CMD_SET_SCREEN:
	case SYS_CMD_CYCLE_SCREEN:
	case SYS_CMD_SET_SKIN:
	case SYS_CMD_RELOAD_SKIN:
	case SYS_CMD_SET_BACKLIGHT:
	case SYS_CMD_DEBUG_OVERLAY:
	case SYS_CMD_GET_INFO:
	case SYS_CMD_ENTER_UPDATE:
	case SYS_CMD_GET_CERT:
	case SYS_CMD_REBOOT:
		return true;
	}
	return false;
}

static telemetry_status_t enqueue_command(const telemetry_raw_packet_t *pkt) {
	if (pkt->length < TELEM_CMD_HEADER_SIZE) {
		ctx.snapshot.packets_errors++;
		return TELEM_ERR_BAD_PAYLOAD;
	}

	const uint8_t cmd = pkt->payload[0];
	const uint8_t seq = pkt->payload[1];

	uint8_t arg_len = pkt->length - TELEM_CMD_HEADER_SIZE;
	if (arg_len > TELEM_CMD_MAX_ARGS) {
		arg_len = TELEM_CMD_MAX_ARGS; /* truncate; framing already bounds LENGTH */
	}

	command_queue_t *q = &ctx.commands;

	/* Repeat of a command already accepted? The host retransmits because
	 * there is no ACK; re-applying a relative command would over-shoot. */
	for (uint8_t i = 0; i < q->recent_len; i++) {
		if (q->recent[i].cmd == cmd && q->recent[i].seq == seq) {
			ctx.snapshot.commands_duplicate++;
			return TELEM_PACKET_READY; /* valid frame, intentionally ignored */
		}
	}

	if (q->count >= TELEM_CMD_QUEUE_DEPTH) {
		/* Drop the newest and deliberately do NOT record it as seen: the
		 * host's next retransmit is the only way this command can still
		 * land, and deduping it away would turn a transient full queue
		 * into permanent loss. */
		ctx.snapshot.commands_dropped++;
		return TELEM_PACKET_READY;
	}

	telemetry_command_t *slot = &q->buf[q->head];
	slot->command = cmd;
	slot->seq = seq;
	slot->arg_len = arg_len;
	if (arg_len > 0) {
		memcpy(slot->args, &pkt->payload[TELEM_CMD_HEADER_SIZE], arg_len);
	}
	memset(&slot->args[arg_len], 0, TELEM_CMD_MAX_ARGS - arg_len);

	q->head = (uint8_t)((q->head + 1) % TELEM_CMD_QUEUE_DEPTH);
	q->count++;
	ctx.snapshot.commands_queued++;
	if (!is_known_command(cmd)) {
		/* Counted, never rejected — that is the forward-compatibility promise.
		 * Bumped alongside commands_queued rather than before the dedupe scan so
		 * a retransmitted unknown command counts once, like every other. */
		ctx.snapshot.commands_unknown++;
	}

	q->recent[q->recent_idx].cmd = cmd;
	q->recent[q->recent_idx].seq = seq;
	q->recent_idx = (uint8_t)((q->recent_idx + 1) % TELEM_CMD_DEDUPE_HISTORY);
	if (q->recent_len < TELEM_CMD_DEDUPE_HISTORY) {
		q->recent_len++;
	}

	return TELEM_PACKET_READY;
}

/* ── Private: enqueue a bulk-transfer frame ───────────────────────────
 * Called from process_packet() with ctx_mutex already held. Copied raw: the
 * update task's libs/fw_update validates lengths and offsets. */
static telemetry_status_t enqueue_xfer(const telemetry_raw_packet_t *pkt) {
	xfer_queue_t *q = &ctx.xfers;
	if (q->count >= TELEM_XFER_QUEUE_DEPTH) {
		/* Drop the newest: the next ACK repeats the expected offset, and the
		 * host resends from there. */
		ctx.snapshot.xfer_dropped++;
		return TELEM_PACKET_READY;
	}

	telemetry_xfer_frame_t *slot = &q->buf[q->head];
	slot->type = pkt->type;
	slot->len = pkt->length;
	memcpy(slot->payload, pkt->payload, pkt->length);

	q->head = (uint8_t)((q->head + 1) % TELEM_XFER_QUEUE_DEPTH);
	q->count++;
	ctx.snapshot.xfer_queued++;
	return TELEM_PACKET_READY;
}
