#include "cert_store.h"
#include <string.h>

void cert_store_init(cert_store_t *s, const cert_store_ops_t *ops, esp_err_t storage_err) {
	if (s == NULL) {
		return;
	}
	if (ops == NULL) {
		memset(&s->ops, 0, sizeof(s->ops));
		s->storage_err = ESP_ERR_INVALID_ARG;
		return;
	}
	s->ops = *ops;
	s->storage_err = storage_err;
}

cert_store_status_t cert_store_load(const cert_store_t *s, uint8_t out[CERT_STORE_SIZE], esp_err_t *err) {
	cert_store_status_t st;
	esp_err_t why;

	if (s == NULL) {
		memset(out, 0, CERT_STORE_SIZE);
		if (err != NULL) {
			*err = ESP_ERR_INVALID_ARG;
		}
		return CERT_STORE_UNAVAILABLE;
	}
	if (s->storage_err != ESP_OK || s->ops.read == NULL) {
		memset(out, 0, CERT_STORE_SIZE);
		if (err != NULL) {
			*err = s->storage_err != ESP_OK ? s->storage_err : ESP_ERR_INVALID_ARG;
		}
		return CERT_STORE_UNAVAILABLE;
	}

	size_t len = 0;
	esp_err_t r = s->ops.read(s->ops.user, out, CERT_STORE_SIZE, &len);
	if (r == ESP_OK && len == CERT_STORE_SIZE) {
		st = CERT_STORE_OK;
		why = ESP_OK;
	} else if (r == ESP_OK || r == ESP_ERR_INVALID_SIZE) {
		st = CERT_STORE_BAD_SIZE;
		why = ESP_ERR_INVALID_SIZE;
	} else if (r == ESP_ERR_NOT_FOUND) {
		st = CERT_STORE_EMPTY;
		why = ESP_ERR_NOT_FOUND;
	} else {
		st = CERT_STORE_UNAVAILABLE;
		why = r;
	}
	if (st != CERT_STORE_OK) {
		memset(out, 0, CERT_STORE_SIZE);
	}
	if (err != NULL) {
		*err = why;
	}
	return st;
}

esp_err_t cert_store_save(const cert_store_t *s, const uint8_t cert[CERT_STORE_SIZE]) {
	if (s == NULL || s->storage_err != ESP_OK || s->ops.write == NULL) {
		return ESP_ERR_INVALID_STATE;
	}
	if (cert == NULL) {
		return ESP_ERR_INVALID_ARG;
	}
	return s->ops.write(s->ops.user, cert, CERT_STORE_SIZE);
}

const char *cert_store_status_name(cert_store_status_t st) {
	switch (st) {
	case CERT_STORE_OK:
		return "ok";
	case CERT_STORE_EMPTY:
		return "empty";
	case CERT_STORE_BAD_SIZE:
		return "bad size";
	case CERT_STORE_UNAVAILABLE:
		return "unavailable";
	}
	return "unknown";
}
