/**
 * @file fw_update_cert_sink.c
 * @brief The device certificate sink. Rules: fw_update_cert_sink.h.
 */

#include "fw_update_cert_sink.h"

#include <string.h>

static void cert_abort(void *user) {
	fw_update_cert_sink_t *s = user;
	memset(s->buf, 0, sizeof s->buf);
	s->len = 0;
	s->open = false;
	s->checked = false;
}

static esp_err_t cert_begin(void *user, uint32_t size) {
	fw_update_cert_sink_t *s = user;
	(void)size; /* already checked against the capacity by fw_update */
	cert_abort(s);
	s->open = true;
	return ESP_OK;
}

static esp_err_t cert_write(void *user, const uint8_t *data, size_t len) {
	fw_update_cert_sink_t *s = user;
	if (!s->open || len > TELEM_XFER_CERT_SIZE - s->len) {
		return ESP_ERR_INVALID_SIZE;
	}
	memcpy(&s->buf[s->len], data, len);
	s->len += len;
	return ESP_OK;
}

static esp_err_t cert_end(void *user) {
	fw_update_cert_sink_t *s = user;
	if (!s->open) {
		return ESP_ERR_INVALID_STATE;
	}
	uint8_t reason = s->check(s->user, s->buf, s->len);
	if (reason == TELEM_LICENSE_VALID) {
		s->checked = true;
		return ESP_OK;
	}
	/* The reason travels as RESULT's err. UNKNOWN is 0, which is ESP_OK. */
	if (reason == TELEM_LICENSE_UNKNOWN) {
		reason = TELEM_LICENSE_VERIFY_ERROR;
	}
	return (esp_err_t)reason;
}

static esp_err_t cert_set_boot(void *user) {
	fw_update_cert_sink_t *s = user;
	if (!s->checked || s->len != TELEM_XFER_CERT_SIZE) {
		return ESP_ERR_INVALID_STATE;
	}
	const esp_err_t err = s->save(s->user, s->buf);
	cert_abort(s);
	return err;
}

void fw_update_cert_sink_init(fw_update_cert_sink_t *s, fw_update_cert_check_fn check, fw_update_cert_save_fn save,
							  void *user) {
	memset(s, 0, sizeof *s);
	s->check = check;
	s->save = save;
	s->user = user;
}

fw_update_sink_t fw_update_cert_sink(fw_update_cert_sink_t *s) {
	return (fw_update_sink_t){
		.kind = TELEM_XFER_KIND_CERTIFICATE,
		.capacity = TELEM_XFER_CERT_SIZE,
		.ops = {.begin = cert_begin,
				.write = cert_write,
				.end = cert_end,
				.abort = cert_abort,
				.set_boot = cert_set_boot,
				.user = s},
	};
}
