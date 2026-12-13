#include "license_port.h"

#include "esp_log.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "license_keys.h"
#include "license_mbedtls.h"
#include <string.h>

static const char *TAG = "LICENSE";

#define BOOT_CHECK_STACK_SIZE 8192 /* mbedTLS */
#define BOOT_CHECK_CORE 1		   /* core 0 is the RGB panel's refill ISR */
#define BOOT_CHECK_PRIORITY 1
#define BOOT_CHECK_TIMEOUT_MS 2000

/* The boot check, shared by app_main and its worker: s_done hands s_result over. */
static StaticSemaphore_t s_done_buf;
static SemaphoreHandle_t s_done;
static const uint8_t *s_cert;
static size_t s_cert_len;
static bool s_started;
/* Not left at zero: 0 is LICENSE_VALID. */
static license_result_t s_result = LICENSE_VERIFY_ERROR;

esp_err_t license_port_device_mac(uint8_t mac[LICENSE_MAC_SIZE])
{
	return esp_efuse_mac_get_default(mac);
}

license_result_t license_port_check(const uint8_t *cert, size_t cert_len, license_fields_t *out)
{
	uint8_t mac[LICENSE_MAC_SIZE];
	esp_err_t err = license_port_device_mac(mac);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "factory MAC unreadable: %s", esp_err_to_name(err));
		if (out != NULL) {
			memset(out, 0, sizeof *out);
		}
		return LICENSE_VERIFY_ERROR;
	}

	size_t key_count = 0;
	const license_key_t *keys = license_trusted_keys(&key_count);
	const license_trust_t trust = {.keys = keys, .key_count = key_count, .verify = license_mbedtls_verify};
	return license_check(cert, cert_len, mac, &trust, out);
}

static void boot_check_task(void *arg)
{
	(void)arg;
	const int64_t start_us = esp_timer_get_time();
	const license_result_t result = license_port_check(s_cert, s_cert_len, NULL);
	const int64_t took_us = esp_timer_get_time() - start_us;
	s_result = result;
	ESP_LOGI(TAG, "boot check: %s in %lld us, stack free %u", license_result_name(result), (long long)took_us,
	         (unsigned)(uxTaskGetStackHighWaterMark(NULL) * sizeof(StackType_t)));
	xSemaphoreGive(s_done);
	vTaskDelete(NULL);
}

void license_port_boot_start(const uint8_t *cert, size_t cert_len)
{
	if (cert == NULL || cert_len == 0) {
		s_result = LICENSE_MISSING;
		return;
	}
	s_cert = cert;
	s_cert_len = cert_len;
	s_done = xSemaphoreCreateBinaryStatic(&s_done_buf);
	if (xTaskCreatePinnedToCore(boot_check_task, "lic_check", BOOT_CHECK_STACK_SIZE, NULL, BOOT_CHECK_PRIORITY, NULL,
	                            BOOT_CHECK_CORE) != pdPASS) {
		ESP_LOGE(TAG, "boot check: could not start the worker task");
		return;
	}
	s_started = true;
}

license_result_t license_port_boot_wait(void)
{
	if (!s_started) {
		return s_result;
	}
	s_started = false;
	/* A semaphore, not a task notification: the drivers app_main calls between
	 * start and wait may use its notification slot. */
	if (xSemaphoreTake(s_done, pdMS_TO_TICKS(BOOT_CHECK_TIMEOUT_MS)) != pdTRUE) {
		ESP_LOGE(TAG, "boot check: no result within %d ms", BOOT_CHECK_TIMEOUT_MS);
		return LICENSE_VERIFY_ERROR;
	}
	return s_result;
}
