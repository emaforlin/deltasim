/**
 * @file fw_update.c
 * @brief The bulk-transfer state machine. Rules: fw_update.h and
 *        docs/architecture/firmware-update.md.
 */

#include "fw_update.h"

#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_log.h"
#endif

static const char *TAG = "FW_UPDATE";

/* ── Frames to the host ───────────────────────────────────────────────── */

static void send_ack(fw_update_t *u) {
	const telemetry_xfer_ack_t ack = {.next_offset = u->next_offset, .block_crc32 = u->last_crc32};
	u->cfg.send(u->cfg.send_user, TELEM_PKT_XFER_ACK, &ack, sizeof ack);
}

static void send_result(fw_update_t *u, xfer_status_t status, esp_err_t err) {
	const telemetry_xfer_result_t r = {.status = (uint8_t)status, .err = (int32_t)err};
	u->cfg.send(u->cfg.send_user, TELEM_PKT_XFER_RESULT, &r, sizeof r);
}

/* ── Ending ───────────────────────────────────────────────────────────── */

static void fail(fw_update_t *u, xfer_status_t status, esp_err_t err) {
	ESP_LOGW(TAG, "transfer aborted at %u of %u bytes: status %d (%s)", (unsigned)u->next_offset, (unsigned)u->size,
			 (int)status, esp_err_to_name(err));
	if (u->sink_open) {
		u->sink->ops.abort(u->sink->ops.user);
		u->sink_open = false;
	}
	u->state = FW_UPDATE_ABORT;
	u->status = status;
	send_result(u, status, err);
}

/* ── Frame handlers ───────────────────────────────────────────────────── */

static const fw_update_sink_t *find_sink(const fw_update_t *u, uint8_t kind) {
	for (size_t i = 0; i < u->cfg.sink_count; i++) {
		if (u->cfg.sinks[i].kind == kind) {
			return &u->cfg.sinks[i];
		}
	}
	return NULL;
}

static void on_begin(fw_update_t *u, const uint8_t *payload, uint8_t len) {
	if (u->state == FW_UPDATE_RECEIVING) {
		/* The host started over without an ABORT: drop this transfer, and the
		 * host begins again from ENTER_UPDATE. */
		fail(u, XFER_ERR_RESTARTED, ESP_OK);
		return;
	}
	if (len < sizeof(telemetry_xfer_begin_t)) {
		fail(u, XFER_ERR_PROTOCOL, ESP_OK);
		return;
	}
	telemetry_xfer_begin_t b;
	memcpy(&b, payload, sizeof b);
	const fw_update_sink_t *sink = find_sink(u, b.kind);
	if (sink == NULL || b.size == 0) {
		ESP_LOGW(TAG, "BEGIN kind %u, %u bytes: not something this dash takes", b.kind, (unsigned)b.size);
		fail(u, XFER_ERR_PROTOCOL, ESP_OK);
		return;
	}
	u->size = b.size;
	if (b.size > sink->capacity) {
		ESP_LOGW(TAG, "BEGIN %u bytes, the slot holds %u", (unsigned)b.size, (unsigned)sink->capacity);
		fail(u, XFER_ERR_TOO_LARGE, ESP_OK);
		return;
	}

	char version[TELEM_XFER_VERSION_LEN + 1];
	memcpy(version, b.version, TELEM_XFER_VERSION_LEN);
	version[TELEM_XFER_VERSION_LEN] = '\0';
	ESP_LOGI(TAG, "BEGIN kind %u, %u bytes, version '%s'", b.kind, (unsigned)b.size, version);

	u->sink = sink;
	esp_err_t err = sink->ops.begin(sink->ops.user, b.size);
	if (err != ESP_OK) {
		fail(u, XFER_ERR_FLASH, err);
		return;
	}
	u->sink_open = true;
	memcpy(u->sha256, b.sha256, sizeof u->sha256);
	xfer_sha256_init(&u->hash);
	u->next_offset = 0;
	u->last_crc32 = 0;
	u->gap_acked = false;
	u->block_len = 0;
	u->state = FW_UPDATE_RECEIVING;
	send_ack(u);
}

/* The block is full, or the object is complete: write it and acknowledge. */
static void flush_block(fw_update_t *u) {
	esp_err_t err = u->sink->ops.write(u->sink->ops.user, u->block, u->block_len);
	if (err != ESP_OK) {
		fail(u, XFER_ERR_FLASH, err);
		return;
	}
	u->last_crc32 = telemetry_crc32(u->block, u->block_len);
	u->block_len = 0;
	send_ack(u);
}

static void on_data(fw_update_t *u, const uint8_t *payload, uint8_t len) {
	if (u->state != FW_UPDATE_RECEIVING || len <= TELEM_XFER_DATA_HEADER) {
		fail(u, XFER_ERR_PROTOCOL, ESP_OK);
		return;
	}
	uint32_t offset;
	memcpy(&offset, payload, sizeof offset);
	const uint8_t *data = payload + TELEM_XFER_DATA_HEADER;
	const uint32_t n = (uint32_t)len - TELEM_XFER_DATA_HEADER;

	if (offset < u->next_offset) {
		/* A repeat: already have it. One that runs over the last acknowledged
		 * offset is the host resending a block whose ACK it never got, so that
		 * ACK goes out again. Without it a lost final ACK stalls the host: every
		 * resend would be a silent repeat. */
		const uint32_t acked = u->next_offset - (uint32_t)u->block_len;
		if (offset < acked && acked <= offset + n) {
			send_ack(u);
		}
		return;
	}
	if (offset > u->next_offset) {
		/* A chunk went missing: say where to resume, once per gap. */
		if (!u->gap_acked) {
			u->gap_acked = true;
			send_ack(u);
		}
		return;
	}
	if (n > u->size - u->next_offset) {
		fail(u, XFER_ERR_PROTOCOL, ESP_OK); /* runs past BEGIN's size */
		return;
	}

	u->gap_acked = false;
	xfer_sha256_update(&u->hash, data, n);
	/* 4096 is not a multiple of the chunk size, so a chunk can straddle two
	 * blocks: fill this one, flush it, carry the rest into the next. */
	uint32_t done = 0;
	while (done < n) {
		uint32_t room = (uint32_t)(TELEM_XFER_BLOCK_SIZE - u->block_len);
		uint32_t take = n - done < room ? n - done : room;
		memcpy(&u->block[u->block_len], data + done, take);
		u->block_len += take;
		u->next_offset += take;
		done += take;
		if (u->block_len == TELEM_XFER_BLOCK_SIZE || u->next_offset == u->size) {
			flush_block(u);
			if (u->state != FW_UPDATE_RECEIVING) {
				return; /* the write failed */
			}
		}
	}
}

static void on_end(fw_update_t *u) {
	if (u->state != FW_UPDATE_RECEIVING) {
		fail(u, XFER_ERR_PROTOCOL, ESP_OK);
		return;
	}
	if (u->next_offset != u->size) {
		fail(u, XFER_ERR_SHORT, ESP_OK);
		return;
	}

	/* The sink validates first (esp_ota_end(): image header and signature),
	 * then the bytes must hash to what BEGIN announced. */
	u->state = FW_UPDATE_VERIFYING;
	esp_err_t err = u->sink->ops.end(u->sink->ops.user);
	if (err != ESP_OK) {
		fail(u, XFER_ERR_IMAGE, err);
		return;
	}
	uint8_t digest[XFER_SHA256_LEN];
	xfer_sha256_final(&u->hash, digest);
	if (memcmp(digest, u->sha256, sizeof digest) != 0) {
		fail(u, XFER_ERR_SHA256, ESP_OK);
		return;
	}
	err = u->sink->ops.set_boot(u->sink->ops.user);
	if (err != ESP_OK) {
		fail(u, XFER_ERR_FLASH, err);
		return;
	}
	u->sink_open = false;
	u->state = FW_UPDATE_DONE;
	u->status = XFER_OK;
	ESP_LOGI(TAG, "%u bytes received and verified", (unsigned)u->size);
	send_result(u, XFER_OK, ESP_OK);
}

/* ── Public API ───────────────────────────────────────────────────────── */

void fw_update_init(fw_update_t *u, const fw_update_config_t *cfg) {
	memset(u, 0, sizeof *u);
	u->cfg = *cfg;
	u->state = FW_UPDATE_IDLE;
	u->status = XFER_READY;
}

void fw_update_start(fw_update_t *u, uint32_t now_ms) {
	u->state = FW_UPDATE_PREPARE;
	u->status = XFER_READY;
	u->sink = NULL;
	u->sink_open = false;
	u->size = 0;
	u->next_offset = 0;
	u->last_frame_ms = now_ms;
	send_result(u, XFER_READY, ESP_OK);
}

void fw_update_on_frame(fw_update_t *u, uint8_t type, const uint8_t *payload, uint8_t len, uint32_t now_ms) {
	if (u->state != FW_UPDATE_PREPARE && u->state != FW_UPDATE_RECEIVING) {
		return;
	}
	u->last_frame_ms = now_ms;

	switch (type) {
	case TELEM_PKT_XFER_BEGIN:
		on_begin(u, payload, len);
		break;
	case TELEM_PKT_XFER_DATA:
		on_data(u, payload, len);
		break;
	case TELEM_PKT_XFER_END:
		on_end(u);
		break;
	case TELEM_PKT_XFER_ABORT:
		fail(u, XFER_ERR_ABORTED, ESP_OK);
		break;
	default:
		break;
	}
}

void fw_update_tick(fw_update_t *u, uint32_t now_ms) {
	if (u->state != FW_UPDATE_PREPARE && u->state != FW_UPDATE_RECEIVING) {
		return;
	}
	/* Unsigned difference: correct across a wrap of the millisecond clock. */
	if ((uint32_t)(now_ms - u->last_frame_ms) >= TELEM_XFER_TIMEOUT_MS) {
		fail(u, XFER_ERR_TIMEOUT, ESP_OK);
	}
}

fw_update_state_t fw_update_state(const fw_update_t *u) { return u->state; }

xfer_status_t fw_update_status(const fw_update_t *u) { return u->status; }
