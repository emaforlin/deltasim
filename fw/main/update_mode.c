#include "update_mode.h"

#include <inttypes.h>
#include <stddef.h>

#include "cert_store.h"
#include "dash_app.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "fw_update.h"
#include "fw_update_cert_sink.h"
#include "host_link.h"
#include "license_port.h"
#include "telemetry_consumer.h"
#include "telemetry_protocol.h"

static const char *TAG = "UPDATE";

/* The certificate check runs mbedTLS's ECP, which needs 8 KB (license_port.h). */
#define UPDATE_TASK_STACK_SIZE 8192
#define UPDATE_TASK_PRIORITY 4 /* above the render task it stands in for, below uart_task (5) */
#define UPDATE_TASK_CORE 0	   /* the render loop's core, parked meanwhile */
#define UPDATE_REBOOT_DELAY_MS 500 /* RESULT OK leaves before the restart */

/* ── The esp_ota_* sink (TELEM_XFER_KIND_FIRMWARE) ────────────────────── */

typedef struct {
	const esp_partition_t *partition; /* the next update slot, found by update_mode_init() */
	esp_ota_handle_t handle;
	bool open; /* begin succeeded, and neither end nor abort has run */
} ota_sink_t;

static ota_sink_t s_ota;

static esp_err_t ota_begin(void *user, uint32_t size) {
	ota_sink_t *s = user;
	(void)size; /* already checked against the capacity by fw_update */
	if (s->partition == NULL) {
		return ESP_ERR_NOT_FOUND;
	}
	/* Sequential writes: each sector is erased as its block arrives, so the ACK
	 * to BEGIN does not wait for a whole-slot erase. */
	esp_err_t err = esp_ota_begin(s->partition, OTA_WITH_SEQUENTIAL_WRITES, &s->handle);
	s->open = (err == ESP_OK);
	return err;
}

static esp_err_t ota_write(void *user, const uint8_t *data, size_t len) {
	ota_sink_t *s = user;
	return esp_ota_write(s->handle, data, len);
}

/* Checks the image header and, with CONFIG_SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT,
 * the signature against the key of the running image. Frees the handle
 * whatever it returns, so abort has nothing left to do after it. */
static esp_err_t ota_end(void *user) {
	ota_sink_t *s = user;
	s->open = false;
	return esp_ota_end(s->handle);
}

static void ota_abort(void *user) {
	ota_sink_t *s = user;
	if (s->open) {
		esp_ota_abort(s->handle);
		s->open = false;
	}
}

static esp_err_t ota_set_boot(void *user) {
	ota_sink_t *s = user;
	return esp_ota_set_boot_partition(s->partition);
}

/* ── The certificate sink (TELEM_XFER_KIND_CERTIFICATE) ───────────────── */

TELEMETRY_STATIC_ASSERT(TELEM_XFER_CERT_SIZE == CERT_STORE_SIZE, "the XFER object is what cert_store holds");
TELEMETRY_STATIC_ASSERT(TELEM_XFER_CERT_SIZE == LICENSE_CERT_SIZE, "the XFER object is what license checks");

static const cert_store_t *s_cert_store;
static fw_update_cert_sink_t s_cert;
static bool s_cert_saved; /* the DONE that follows stored a certificate */

static uint8_t cert_check(void *user, const uint8_t *cert, size_t len) {
	(void)user;
	const int64_t start_us = esp_timer_get_time();
	/* CERT_STORE_OK: the bytes are here; only the check's result is mapped. */
	const uint8_t state = dash_app_license_state(CERT_STORE_OK, license_port_check(cert, len, NULL));
	ESP_LOGI(TAG, "certificate check: %s in %lld us, stack free %u", dash_app_license_state_name(state),
			 (long long)(esp_timer_get_time() - start_us),
			 (unsigned)(uxTaskGetStackHighWaterMark(NULL) * sizeof(StackType_t)));
	return state;
}

static esp_err_t cert_save(void *user, const uint8_t cert[TELEM_XFER_CERT_SIZE]) {
	(void)user;
	esp_err_t err = cert_store_save(s_cert_store, cert);
	if (err == ESP_OK) {
		s_cert_saved = true;
		ESP_LOGI(TAG, "certificate stored, crc32 %08" PRIx32, telemetry_crc32(cert, TELEM_XFER_CERT_SIZE));
	} else {
		ESP_LOGE(TAG, "certificate not stored: %s", esp_err_to_name(err));
	}
	return err;
}

/* ── The state machine and its link ───────────────────────────────────── */

static fw_update_sink_t s_sinks[2];
static fw_update_t s_update; /* holds a 4 KB block: static, not on a task stack */
static volatile bool s_active;

static void send_frame(void *user, uint8_t type, const void *payload, uint8_t len) {
	(void)user;
	esp_err_t err = host_link_send_frame(type, payload, len);
	if (err != ESP_OK) {
		ESP_LOGW(TAG, "frame 0x%02X not sent: %s", type, esp_err_to_name(err));
	}
}

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

void update_mode_init(const cert_store_t *store) {
	s_cert_store = store;
	fw_update_cert_sink_init(&s_cert, cert_check, cert_save, NULL);
	s_ota.partition = esp_ota_get_next_update_partition(NULL);
	s_ota.open = false;
	s_sinks[0] = (fw_update_sink_t){
		.kind = TELEM_XFER_KIND_FIRMWARE,
		/* No slot: capacity 0, and every BEGIN is XFER_ERR_TOO_LARGE. */
		.capacity = s_ota.partition != NULL ? (uint32_t)s_ota.partition->size : 0,
		.ops = {.begin = ota_begin,
				.write = ota_write,
				.end = ota_end,
				.abort = ota_abort,
				.set_boot = ota_set_boot,
				.user = &s_ota},
	};
	s_sinks[1] = fw_update_cert_sink(&s_cert);
	const fw_update_config_t cfg = {
		.sinks = s_sinks,
		.sink_count = sizeof s_sinks / sizeof s_sinks[0],
		.send = send_frame,
		.send_user = NULL,
	};
	fw_update_init(&s_update, &cfg);

	if (s_ota.partition != NULL) {
		ESP_LOGI(TAG, "updates go to %s (%lu KB)", s_ota.partition->label,
				 (unsigned long)(s_ota.partition->size / 1024));
	} else {
		ESP_LOGW(TAG, "no OTA slot to update into: every update will be refused");
	}
}

bool update_mode_accepts(uint32_t baud) {
	switch (baud) {
	case 0:
	case 115200:
	case 230400:
	case 460800:
	case 921600:
		return true;
	default:
		return false;
	}
}

/* RESULT for an ENTER_UPDATE turned away by the hook, at 115200: the dash never
 * leaves normal mode. */
static void send_refusal(xfer_status_t status, esp_err_t err) {
	const telemetry_xfer_result_t r = {.status = (uint8_t)status, .err = (int32_t)err};
	send_frame(NULL, TELEM_PKT_XFER_RESULT, &r, sizeof r);
}

void update_mode_refuse(uint32_t baud) {
	ESP_LOGW(TAG, "ENTER_UPDATE at %lu baud: not a rate this dash switches to", (unsigned long)baud);
	send_refusal(XFER_ERR_PROTOCOL, ESP_OK);
}

void update_mode_refuse_unconfirmed(void) {
	ESP_LOGW(TAG, "ENTER_UPDATE: this image is still PENDING_VERIFY, and esp_ota_begin() refuses until its "
				  "self-test marks it valid");
	send_refusal(XFER_ERR_FLASH, ESP_ERR_OTA_ROLLBACK_INVALID_STATE);
}

bool update_mode_active(void) { return s_active; }

/* ── The update task ──────────────────────────────────────────────────── */

typedef struct {
	uint32_t baud;
	TaskHandle_t waiter; /* the render task, parked in update_mode_run() */
} update_run_t;

static void update_task(void *arg) {
	const update_run_t *run = arg;

	telemetry_consumer_clear_xfer(); /* stale frames from before update mode */
	s_active = true;
	s_cert_saved = false;
	fw_update_start(&s_update, now_ms()); /* RESULT READY, still at 115200 */
	/* Waits for READY to leave, then the dash switches; the host does once it has
	 * read READY. A failed switch leaves UART0 at 115200, and the transfer then
	 * times out like a pulled cable. */
	host_link_reconfigure(run->baud, HOST_LINK_UPDATE_RX_BUF_SIZE);

	fw_update_state_t state = fw_update_state(&s_update);
	while (state == FW_UPDATE_PREPARE || state == FW_UPDATE_RECEIVING) {
		telemetry_xfer_frame_t f;
		while (telemetry_consumer_take_xfer(&f)) {
			fw_update_on_frame(&s_update, f.type, f.payload, f.len, now_ms());
		}
		fw_update_tick(&s_update, now_ms());
		state = fw_update_state(&s_update);
		/* One tick: the idle task on this core runs, and the ring (32 frames,
		 * ~23 ms of DATA at 921600 baud) is drained far more often than it fills. */
		vTaskDelay(pdMS_TO_TICKS(1));
	}

	if (state == FW_UPDATE_DONE) {
		ESP_LOGI(TAG, "%s; rebooting in %d ms", s_cert_saved ? "certificate stored" : "image installed",
				 UPDATE_REBOOT_DELAY_MS);
		vTaskDelay(pdMS_TO_TICKS(UPDATE_REBOOT_DELAY_MS));
		esp_restart(); /* does not return */
	}

	/* The RESULT with the reason went out at the transfer's baud; now back. */
	ESP_LOGW(TAG, "update failed (status %d); back to %d baud", (int)fw_update_status(&s_update), HOST_LINK_BAUD);
	host_link_reconfigure(HOST_LINK_BAUD, HOST_LINK_RX_BUF_SIZE);
	telemetry_consumer_clear_xfer();
	s_active = false;
	xTaskNotifyGive(run->waiter);
	vTaskDelete(NULL);
}

void update_mode_run(uint32_t baud) {
	/* On this stack: the task notifies only once it is done with it. */
	update_run_t run = {
		.baud = baud == 0 ? HOST_LINK_BAUD : baud,
		.waiter = xTaskGetCurrentTaskHandle(),
	};
	ESP_LOGW(TAG, "update mode at %lu baud: rendering parked, backlight off", (unsigned long)run.baud);
	if (xTaskCreatePinnedToCore(update_task, "fw_update", UPDATE_TASK_STACK_SIZE, &run, UPDATE_TASK_PRIORITY, NULL,
								UPDATE_TASK_CORE) != pdPASS) {
		/* No READY goes out, so the host gives up after its own timeout. */
		ESP_LOGE(TAG, "could not start the update task; ENTER_UPDATE ignored");
		return;
	}
	ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
	ESP_LOGI(TAG, "update mode left; rendering resumes");
}
