#include "cert_store_nvs.h"
#include "esp_log.h"
#include "nvs.h"

static const char *TAG = "CERT_NVS";

#define CERT_NVS_NAMESPACE "license"
#define CERT_NVS_KEY       "cert"

static esp_err_t nvs_cert_read(void *user, uint8_t *buf, size_t cap, size_t *len) {
	(void)user;
	nvs_handle_t h;
	esp_err_t err = nvs_open(CERT_NVS_NAMESPACE, NVS_READONLY, &h);
	if (err == ESP_ERR_NVS_NOT_FOUND) {
		return ESP_ERR_NOT_FOUND; /* namespace never written */
	}
	if (err != ESP_OK) {
		return err;
	}
	size_t n = cap;
	err = nvs_get_blob(h, CERT_NVS_KEY, buf, &n);
	nvs_close(h);
	if (err == ESP_ERR_NVS_NOT_FOUND) {
		return ESP_ERR_NOT_FOUND;
	}
	if (err == ESP_ERR_NVS_INVALID_LENGTH) {
		*len = n; /* the stored size */
		return ESP_ERR_INVALID_SIZE;
	}
	if (err != ESP_OK) {
		return err;
	}
	*len = n;
	return ESP_OK;
}

/* NVS writes the new version of a blob before it erases the old one, so a power
 * cut leaves the old certificate or the new, never a mix. */
static esp_err_t nvs_cert_write(void *user, const uint8_t *buf, size_t len) {
	(void)user;
	nvs_handle_t h;
	esp_err_t err = nvs_open(CERT_NVS_NAMESPACE, NVS_READWRITE, &h);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "open failed (%s)", esp_err_to_name(err));
		return err;
	}
	err = nvs_set_blob(h, CERT_NVS_KEY, buf, len);
	if (err == ESP_OK) {
		err = nvs_commit(h);
	}
	nvs_close(h);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "write failed (%s)", esp_err_to_name(err));
	}
	return err;
}

const cert_store_ops_t *cert_store_nvs_ops(void) {
	static const cert_store_ops_t ops = {.read = nvs_cert_read, .write = nvs_cert_write, .user = NULL};
	return &ops;
}
