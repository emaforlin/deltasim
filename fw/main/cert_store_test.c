#include "cert_store_test.h"

#ifdef FW_CERT_STORE_TEST
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "telemetry_protocol.h"
#include <inttypes.h>
#include <string.h>

#warning "cert store test image: rewrites the certificate at every boot"

static const char *TAG = "CERT_TEST";

#define TEST_DURATION_US (10LL * 1000 * 1000)

static uint8_t s_pattern_a[CERT_STORE_SIZE];
static uint8_t s_pattern_b[CERT_STORE_SIZE];

void cert_store_test_run(const cert_store_t *store, cert_store_status_t status, const uint8_t cert[CERT_STORE_SIZE]) {
	for (size_t i = 0; i < CERT_STORE_SIZE; i++) {
		s_pattern_a[i] = (uint8_t)i;
		s_pattern_b[i] = (uint8_t)(0xFF - i);
	}

	if (status == CERT_STORE_OK && memcmp(cert, s_pattern_a, CERT_STORE_SIZE) == 0) {
		ESP_LOGI(TAG, "cert-test: read A");
	} else if (status == CERT_STORE_OK && memcmp(cert, s_pattern_b, CERT_STORE_SIZE) == 0) {
		ESP_LOGI(TAG, "cert-test: read B");
	} else {
		ESP_LOGW(TAG, "cert-test: read neither A nor B (%s)", cert_store_status_name(status));
	}

	ESP_LOGI(TAG, "cert-test: replacing the certificate for 10 s, cut the power at any time");
	const int64_t start = esp_timer_get_time();
	unsigned saves = 0;
	bool use_a = true;
	while (esp_timer_get_time() - start < TEST_DURATION_US) {
		esp_err_t err = cert_store_save(store, use_a ? s_pattern_a : s_pattern_b);
		if (err != ESP_OK) {
			ESP_LOGE(TAG, "cert-test: save %u failed (%s)", saves + 1, esp_err_to_name(err));
			return;
		}
		saves++;
		use_a = !use_a;
		vTaskDelay(pdMS_TO_TICKS(2));
	}
	esp_err_t err = cert_store_save(store, s_pattern_a);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "cert-test: save %u failed (%s)", saves + 1, esp_err_to_name(err));
		return;
	}
	saves++;
	ESP_LOGI(TAG, "cert-test: done, %u saves, stored A, crc32 %08" PRIx32, saves,
	         telemetry_crc32(s_pattern_a, CERT_STORE_SIZE));
}
#endif /* FW_CERT_STORE_TEST */
