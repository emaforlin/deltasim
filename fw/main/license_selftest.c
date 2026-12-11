/*
 * Bench-only licence self-test (#162). Compiled in every build, so the board's
 * -Werror=all keeps it building; app_main calls license_selftest_run() only in an
 * image built with -DFW_LICENSE_SELFTEST=ON, in its own build directory:
 *   idf.py -B build-license-selftest -DFW_LICENSE_SELFTEST=ON build
 * It runs deltasim-web's golden vectors through the board's mbedTLS (hardware SHA)
 * and logs one summary line, repeated every 10 s so a log read that starts after
 * boot still sees it. It trusts the test key: never build it in fw/build.
 */

#include "license_port.h"

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "license_golden_vectors.h"
#include "license_keys.h"
#include "license_mbedtls.h"
#include <stdio.h>
#include <string.h>

#if defined(FW_LICENSE_SELFTEST) && defined(CONFIG_SECURE_BOOT)
#error "the licence self-test trusts the test key: bench builds only"
#endif

static const char *TAG = "LICENSE";

#define SELFTEST_STACK_SIZE 8192
#define SELFTEST_CHECKS 10
#define SELFTEST_GAP_MS 10 /* keeps the task watchdog fed: a watchdog event fails the OTA self-test */
#define SELFTEST_REPEAT_MS 10000
#define SUMMARY_SIZE 256

static char s_summary[SUMMARY_SIZE];
static bool s_pass;

static int s_ok;
static int64_t s_max_verify_us;
static char s_failed[96];

static void note_failure(const char *name)
{
	size_t used = strlen(s_failed);
	snprintf(s_failed + used, sizeof s_failed - used, "%s%s", used > 0 ? "," : "", name);
}

static bool fields_equal(const license_fields_t *a, const license_fields_t *b)
{
	return a->version == b->version && a->key_id == b->key_id && memcmp(a->mac, b->mac, sizeof a->mac) == 0 &&
	       memcmp(a->license_id, b->license_id, sizeof a->license_id) == 0 &&
	       memcmp(a->user_id, b->user_id, sizeof a->user_id) == 0 && a->issued_at == b->issued_at;
}

static void check_vector(const license_golden_vector_t *v)
{
	static const uint8_t default_mac[LICENSE_MAC_SIZE] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x01};
	const license_trust_t trust = {
	    .keys = license_golden_keys, .key_count = license_golden_key_count, .verify = license_mbedtls_verify};
	license_fields_t out;

	int64_t start = esp_timer_get_time();
	license_result_t result =
	    license_check(v->certificate, LICENSE_CERT_SIZE, v->has_fields ? v->fields.mac : default_mac, &trust, &out);
	int64_t took = esp_timer_get_time() - start;
	if (took > s_max_verify_us) {
		s_max_verify_us = took;
	}

	const char *got = license_result_name(result);
	if (strcmp(got, v->expected) != 0) {
		ESP_LOGE(TAG, "[FAIL] %s: got %s, expected %s", v->name, got, v->expected);
		note_failure(v->name);
	} else if (v->has_fields && !fields_equal(&out, &v->fields)) {
		ESP_LOGE(TAG, "[FAIL] %s: got %s, but the parsed fields differ", v->name, got);
		note_failure(v->name);
	} else {
		ESP_LOGI(TAG, "[ok] %s: %s (%lld us)", v->name, got, (long long)took);
		s_ok++;
	}
}

static void check_device_mac(void)
{
	/* The real MAC read, the compiled-in keys and mbedTLS together. This board's MAC is
	 * not aa:bb:cc:dd:ee:01, so the genuine "valid" certificate is for another device. */
	for (size_t i = 0; i < license_golden_vector_count; i++) {
		const license_golden_vector_t *v = &license_golden_vectors[i];
		if (strcmp(v->name, "valid") != 0) {
			continue;
		}
		license_result_t result = license_port_check(v->certificate, LICENSE_CERT_SIZE, NULL);
		if (result == LICENSE_WRONG_DEVICE) {
			ESP_LOGI(TAG, "[ok] device_mac: %s", license_result_name(result));
			s_ok++;
		} else {
			ESP_LOGE(TAG, "[FAIL] device_mac: got %s, expected wrong_device", license_result_name(result));
			note_failure("device_mac");
		}
		return;
	}
	ESP_LOGE(TAG, "[FAIL] device_mac: no \"valid\" vector");
	note_failure("device_mac");
}

static void check_compiled_keys(void)
{
	size_t count = 0;
	const license_key_t *keys = license_trusted_keys(&count);
	if (keys != NULL && count >= 1 && keys[0].key_id == license_golden_keys[0].key_id &&
	    memcmp(keys[0].public_key, license_golden_keys[0].public_key, LICENSE_PUBKEY_SIZE) == 0) {
		ESP_LOGI(TAG, "[ok] compiled_keys: key_id %u", (unsigned)keys[0].key_id);
		s_ok++;
	} else {
		ESP_LOGE(TAG, "[FAIL] compiled_keys: test key not compiled in: CONFIG_LICENSE_TRUST_TEST_KEY=n");
		note_failure("compiled_keys");
	}
}

static void selftest_task(void *arg)
{
	TaskHandle_t waiter = (TaskHandle_t)arg;

	s_ok = 0;
	s_max_verify_us = 0;
	s_failed[0] = '\0';

	/* Checks 1-8: the golden vectors. */
	for (size_t i = 0; i < license_golden_vector_count; i++) {
		check_vector(&license_golden_vectors[i]);
		vTaskDelay(pdMS_TO_TICKS(SELFTEST_GAP_MS));
	}
	if (license_golden_vector_count != SELFTEST_CHECKS - 2) {
		ESP_LOGE(TAG, "[FAIL] vectors: %u golden vectors, expected %d", (unsigned)license_golden_vector_count,
		         SELFTEST_CHECKS - 2);
		note_failure("vector_count");
	}

	check_device_mac();
	vTaskDelay(pdMS_TO_TICKS(SELFTEST_GAP_MS));
	check_compiled_keys();

	uint8_t mac[LICENSE_MAC_SIZE] = {0};
	(void)license_port_device_mac(mac);
	s_pass = s_failed[0] == '\0' && s_ok == SELFTEST_CHECKS;
	unsigned stack_free = (unsigned)(uxTaskGetStackHighWaterMark(NULL) * sizeof(StackType_t));
	if (s_pass) {
		snprintf(s_summary, sizeof s_summary,
		         "LICENSE SELFTEST: PASS %d/%d mac=%02x:%02x:%02x:%02x:%02x:%02x max_verify_us=%lld stack_free=%u", s_ok,
		         SELFTEST_CHECKS, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], (long long)s_max_verify_us,
		         stack_free);
	} else {
		snprintf(s_summary, sizeof s_summary,
		         "LICENSE SELFTEST: FAIL %d/%d failed=%s mac=%02x:%02x:%02x:%02x:%02x:%02x max_verify_us=%lld "
		         "stack_free=%u",
		         s_ok, SELFTEST_CHECKS, s_failed, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
		         (long long)s_max_verify_us, stack_free);
	}

	/* The summary is complete before app_main wakes. */
	xTaskNotifyGive(waiter);
	for (;;) {
		if (s_pass) {
			ESP_LOGI(TAG, "%s", s_summary);
		} else {
			ESP_LOGE(TAG, "%s", s_summary);
		}
		vTaskDelay(pdMS_TO_TICKS(SELFTEST_REPEAT_MS));
	}
}

void license_selftest_run(void)
{
	/* A worker on core 1 with its own 8 KB stack: app_main's task has 3584 bytes and
	 * mbedTLS's ECP is stack-hungry. */
	if (xTaskCreatePinnedToCore(selftest_task, "lic_selftest", SELFTEST_STACK_SIZE, xTaskGetCurrentTaskHandle(), 1,
	                            NULL, 1) != pdPASS) {
		ESP_LOGE(TAG, "LICENSE SELFTEST: FAIL could not start the worker task");
		return;
	}
	ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
}
