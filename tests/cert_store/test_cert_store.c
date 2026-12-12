/**
 * @file test_cert_store.c
 * @brief The certificate store (#161) against a RAM fake backend.
 *
 * The fake stands where the firmware's NVS backend stands: it keeps one blob,
 * counts calls and fails on request. `out` is filled with 0xCC before each load
 * so that zeroing on a failure is visible.
 */

#include "cert_store.h"
#include "unity.h"
#include <string.h>

static struct {
	uint8_t blob[256];
	size_t blob_len;
	bool present;
	int read_calls, write_calls;
	size_t last_write_len;
	esp_err_t read_err, write_err;
} s_fake;

static int s_user; /* only its address matters */

static esp_err_t fake_read(void *user, uint8_t *buf, size_t cap, size_t *len) {
	TEST_ASSERT_EQUAL_PTR(&s_user, user);
	s_fake.read_calls++;
	if (s_fake.read_err != ESP_OK) {
		return s_fake.read_err;
	}
	if (!s_fake.present) {
		return ESP_ERR_NOT_FOUND;
	}
	if (s_fake.blob_len > cap) {
		*len = s_fake.blob_len;
		return ESP_ERR_INVALID_SIZE;
	}
	memcpy(buf, s_fake.blob, s_fake.blob_len);
	*len = s_fake.blob_len;
	return ESP_OK;
}

static esp_err_t fake_write(void *user, const uint8_t *buf, size_t len) {
	TEST_ASSERT_EQUAL_PTR(&s_user, user);
	s_fake.write_calls++;
	s_fake.last_write_len = len;
	if (s_fake.write_err != ESP_OK) {
		return s_fake.write_err;
	}
	TEST_ASSERT_TRUE(len <= sizeof(s_fake.blob));
	memcpy(s_fake.blob, buf, len);
	s_fake.blob_len = len;
	s_fake.present = true;
	return ESP_OK;
}

static const cert_store_ops_t k_ops = {.read = fake_read, .write = fake_write, .user = &s_user};

static cert_store_t s_store;
static uint8_t s_out[CERT_STORE_SIZE];
static uint8_t s_zero[CERT_STORE_SIZE];

static void fill_pattern(uint8_t *p, size_t n) {
	for (size_t i = 0; i < n; i++) {
		p[i] = (uint8_t)(i * 7u + 3u);
	}
}

void setUp(void) {
	memset(&s_fake, 0, sizeof(s_fake));
	memset(s_zero, 0, sizeof(s_zero));
	memset(s_out, 0xCC, sizeof(s_out));
	cert_store_init(&s_store, &k_ops, ESP_OK);
}

void tearDown(void) {}

static void test_load_stored_certificate(void) {
	fill_pattern(s_fake.blob, CERT_STORE_SIZE);
	s_fake.blob_len = CERT_STORE_SIZE;
	s_fake.present = true;
	esp_err_t err = ESP_FAIL;
	TEST_ASSERT_EQUAL(CERT_STORE_OK, cert_store_load(&s_store, s_out, &err));
	TEST_ASSERT_EQUAL(ESP_OK, err);
	TEST_ASSERT_EQUAL_MEMORY(s_fake.blob, s_out, CERT_STORE_SIZE);
}

static void test_save_then_load_round_trip(void) {
	uint8_t cert[CERT_STORE_SIZE];
	fill_pattern(cert, sizeof(cert));
	TEST_ASSERT_EQUAL(ESP_OK, cert_store_save(&s_store, cert));
	TEST_ASSERT_EQUAL(1, s_fake.write_calls);
	TEST_ASSERT_EQUAL_UINT32(CERT_STORE_SIZE, (uint32_t)s_fake.last_write_len);
	TEST_ASSERT_EQUAL(CERT_STORE_OK, cert_store_load(&s_store, s_out, NULL));
	TEST_ASSERT_EQUAL_MEMORY(cert, s_out, CERT_STORE_SIZE);
}

static void test_nothing_stored_is_empty(void) {
	esp_err_t err = ESP_OK;
	TEST_ASSERT_EQUAL(CERT_STORE_EMPTY, cert_store_load(&s_store, s_out, &err));
	TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);
	TEST_ASSERT_EQUAL_MEMORY(s_zero, s_out, CERT_STORE_SIZE);
}

static void test_short_blob_is_bad_size_and_zeroed(void) {
	fill_pattern(s_fake.blob, 50);
	s_fake.blob_len = 50;
	s_fake.present = true;
	esp_err_t err = ESP_OK;
	TEST_ASSERT_EQUAL(CERT_STORE_BAD_SIZE, cert_store_load(&s_store, s_out, &err));
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE, err);
	TEST_ASSERT_EQUAL_MEMORY(s_zero, s_out, CERT_STORE_SIZE);
}

static void test_long_blob_is_bad_size_and_zeroed(void) {
	s_fake.blob_len = 200;
	s_fake.present = true;
	esp_err_t err = ESP_OK;
	TEST_ASSERT_EQUAL(CERT_STORE_BAD_SIZE, cert_store_load(&s_store, s_out, &err));
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE, err);
	TEST_ASSERT_EQUAL_MEMORY(s_zero, s_out, CERT_STORE_SIZE);
}

static void test_read_failure_is_unavailable(void) {
	s_fake.read_err = ESP_FAIL;
	esp_err_t err = ESP_OK;
	TEST_ASSERT_EQUAL(CERT_STORE_UNAVAILABLE, cert_store_load(&s_store, s_out, &err));
	TEST_ASSERT_EQUAL(ESP_FAIL, err);
	TEST_ASSERT_EQUAL_MEMORY(s_zero, s_out, CERT_STORE_SIZE);
}

static void test_storage_init_failure_touches_nothing(void) {
	uint8_t cert[CERT_STORE_SIZE] = {0};
	fill_pattern(s_fake.blob, CERT_STORE_SIZE);
	s_fake.blob_len = CERT_STORE_SIZE;
	s_fake.present = true;
	cert_store_init(&s_store, &k_ops, ESP_ERR_NO_MEM);
	esp_err_t err = ESP_OK;
	TEST_ASSERT_EQUAL(CERT_STORE_UNAVAILABLE, cert_store_load(&s_store, s_out, &err));
	TEST_ASSERT_EQUAL(ESP_ERR_NO_MEM, err);
	TEST_ASSERT_EQUAL_MEMORY(s_zero, s_out, CERT_STORE_SIZE);
	TEST_ASSERT_EQUAL(0, s_fake.read_calls);
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, cert_store_save(&s_store, cert));
	TEST_ASSERT_EQUAL(0, s_fake.write_calls);
}

static void test_null_ops_is_unavailable(void) {
	uint8_t cert[CERT_STORE_SIZE] = {0};
	cert_store_init(&s_store, NULL, ESP_OK);
	TEST_ASSERT_EQUAL(CERT_STORE_UNAVAILABLE, cert_store_load(&s_store, s_out, NULL));
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, cert_store_save(&s_store, cert));
}

static void test_null_arguments(void) {
	uint8_t cert[CERT_STORE_SIZE] = {0};
	TEST_ASSERT_EQUAL(CERT_STORE_UNAVAILABLE, cert_store_load(NULL, s_out, NULL));
	TEST_ASSERT_EQUAL_MEMORY(s_zero, s_out, CERT_STORE_SIZE);
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, cert_store_save(&s_store, NULL));
	TEST_ASSERT_EQUAL(0, s_fake.write_calls);
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, cert_store_save(NULL, cert));
}

static void test_write_error_is_returned_as_is(void) {
	uint8_t cert[CERT_STORE_SIZE] = {0};
	s_fake.write_err = ESP_ERR_NO_MEM;
	TEST_ASSERT_EQUAL(ESP_ERR_NO_MEM, cert_store_save(&s_store, cert));
	TEST_ASSERT_EQUAL(1, s_fake.write_calls);
}

static void test_status_names(void) {
	TEST_ASSERT_EQUAL_STRING("ok", cert_store_status_name(CERT_STORE_OK));
	TEST_ASSERT_EQUAL_STRING("empty", cert_store_status_name(CERT_STORE_EMPTY));
	TEST_ASSERT_EQUAL_STRING("bad size", cert_store_status_name(CERT_STORE_BAD_SIZE));
	TEST_ASSERT_EQUAL_STRING("unavailable", cert_store_status_name(CERT_STORE_UNAVAILABLE));
	TEST_ASSERT_EQUAL_STRING("unknown", cert_store_status_name((cert_store_status_t)99));
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_load_stored_certificate);
	RUN_TEST(test_save_then_load_round_trip);
	RUN_TEST(test_nothing_stored_is_empty);
	RUN_TEST(test_short_blob_is_bad_size_and_zeroed);
	RUN_TEST(test_long_blob_is_bad_size_and_zeroed);
	RUN_TEST(test_read_failure_is_unavailable);
	RUN_TEST(test_storage_init_failure_touches_nothing);
	RUN_TEST(test_null_ops_is_unavailable);
	RUN_TEST(test_null_arguments);
	RUN_TEST(test_write_error_is_returned_as_is);
	RUN_TEST(test_status_names);
	return UNITY_END();
}
