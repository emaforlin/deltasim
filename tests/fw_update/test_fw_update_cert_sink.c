/**
 * @file test_fw_update_cert_sink.c
 * @brief The device certificate sink (#165) under the real state machine.
 *
 * The check and the store the firmware injects are faked here; every frame
 * fw_update sends is captured, so each test checks the wire as the host would
 * see it. Time is passed in, never read.
 */

#include "fw_update.h"
#include "fw_update_cert_sink.h"
#include "telemetry_protocol.h"
#include "unity.h"
#include "xfer_sha256.h"
#include <string.h>

#define MAX_SENT 16

/* ── Fake check and store ─────────────────────────────────────────────── */

static struct {
	int check_calls, save_calls;
	size_t check_len;
	uint8_t checked[TELEM_XFER_CERT_SIZE];
	uint8_t saved[TELEM_XFER_CERT_SIZE];
	uint8_t check_result;
	esp_err_t save_err;
} s_fake;

static int s_user; /* only its address matters */

static uint8_t fake_check(void *user, const uint8_t *cert, size_t len) {
	TEST_ASSERT_EQUAL_PTR(&s_user, user);
	TEST_ASSERT_TRUE(len <= TELEM_XFER_CERT_SIZE);
	s_fake.check_calls++;
	s_fake.check_len = len;
	memcpy(s_fake.checked, cert, len);
	return s_fake.check_result;
}

static esp_err_t fake_save(void *user, const uint8_t cert[TELEM_XFER_CERT_SIZE]) {
	TEST_ASSERT_EQUAL_PTR(&s_user, user);
	s_fake.save_calls++;
	memcpy(s_fake.saved, cert, TELEM_XFER_CERT_SIZE);
	return s_fake.save_err;
}

/* ── Captured frames ──────────────────────────────────────────────────── */

typedef struct {
	uint8_t type;
	uint8_t len;
	uint8_t payload[TELEMETRY_MAX_PAYLOAD];
} sent_t;

static sent_t s_sent[MAX_SENT];
static int s_sent_count;

static void fake_send(void *user, uint8_t type, const void *payload, uint8_t len) {
	(void)user;
	TEST_ASSERT_TRUE_MESSAGE(s_sent_count < MAX_SENT, "too many frames sent");
	TEST_ASSERT_TRUE(len <= TELEMETRY_MAX_PAYLOAD);
	s_sent[s_sent_count].type = type;
	s_sent[s_sent_count].len = len;
	memcpy(s_sent[s_sent_count].payload, payload, len);
	s_sent_count++;
}

static void assert_ack(int i, uint32_t next_offset, uint32_t crc32) {
	TEST_ASSERT_TRUE(i < s_sent_count);
	TEST_ASSERT_EQUAL_HEX8(TELEM_PKT_XFER_ACK, s_sent[i].type);
	telemetry_xfer_ack_t ack;
	TEST_ASSERT_EQUAL_UINT8(sizeof ack, s_sent[i].len);
	memcpy(&ack, s_sent[i].payload, sizeof ack);
	TEST_ASSERT_EQUAL_UINT32(next_offset, ack.next_offset);
	TEST_ASSERT_EQUAL_HEX32(crc32, ack.block_crc32);
}

static void assert_result(int i, xfer_status_t status, int32_t err) {
	TEST_ASSERT_TRUE(i >= 0 && i < s_sent_count);
	TEST_ASSERT_EQUAL_HEX8(TELEM_PKT_XFER_RESULT, s_sent[i].type);
	telemetry_xfer_result_t r;
	TEST_ASSERT_EQUAL_UINT8(sizeof r, s_sent[i].len);
	memcpy(&r, s_sent[i].payload, sizeof r);
	TEST_ASSERT_EQUAL_UINT8(status, r.status);
	TEST_ASSERT_EQUAL_INT32(err, r.err);
}

/* The last frame sent: the verdict. */
static void assert_verdict(xfer_status_t status, int32_t err) { assert_result(s_sent_count - 1, status, err); }

/* ── The machine under test, and the host's side of the wire ──────────── */

static fw_update_t s_u;
static fw_update_cert_sink_t s_sink;
static fw_update_sink_t s_sinks[1];
static uint8_t s_cert[TELEM_XFER_CERT_SIZE + 1];

void setUp(void) {
	memset(&s_fake, 0, sizeof s_fake);
	s_fake.check_result = TELEM_LICENSE_VALID;
	memset(s_sent, 0, sizeof s_sent);
	s_sent_count = 0;
	for (size_t i = 0; i < sizeof s_cert; i++) {
		s_cert[i] = (uint8_t)(i * 7u + 1u);
	}
	fw_update_cert_sink_init(&s_sink, fake_check, fake_save, &s_user);
	s_sinks[0] = fw_update_cert_sink(&s_sink);
	const fw_update_config_t cfg = {.sinks = s_sinks, .sink_count = 1, .send = fake_send, .send_user = NULL};
	fw_update_init(&s_u, &cfg);
}
void tearDown(void) {}

static void assert_buffer_zeroed(void) {
	static const uint8_t zeros[TELEM_XFER_CERT_SIZE];
	TEST_ASSERT_EQUAL_UINT8_ARRAY(zeros, s_sink.buf, TELEM_XFER_CERT_SIZE);
	TEST_ASSERT_EQUAL_UINT32(0, s_sink.len);
}

static void send_begin(uint32_t size, uint32_t now) {
	telemetry_xfer_begin_t b;
	memset(&b, 0, sizeof b);
	b.kind = TELEM_XFER_KIND_CERTIFICATE;
	b.size = size;
	xfer_sha256_t ctx;
	xfer_sha256_init(&ctx);
	xfer_sha256_update(&ctx, s_cert, size <= sizeof s_cert ? size : sizeof s_cert);
	xfer_sha256_final(&ctx, b.sha256);
	strcpy(b.version, "0123456789ab");
	fw_update_on_frame(&s_u, TELEM_PKT_XFER_BEGIN, (const uint8_t *)&b, sizeof b, now);
}

static void send_data(uint32_t offset, uint32_t n, uint32_t now) {
	telemetry_xfer_data_t d;
	d.offset = offset;
	memcpy(d.data, &s_cert[offset], n);
	fw_update_on_frame(&s_u, TELEM_PKT_XFER_DATA, (const uint8_t *)&d, (uint8_t)(TELEM_XFER_DATA_HEADER + n), now);
}

static void send_end(uint32_t now) { fw_update_on_frame(&s_u, TELEM_PKT_XFER_END, NULL, 0, now); }

/* BEGIN, the two DATA frames of @p size bytes, END. */
static void transfer(uint32_t size, uint32_t now) {
	send_begin(size, now);
	send_data(0, TELEM_XFER_DATA_MAX, now);
	send_data(TELEM_XFER_DATA_MAX, size - TELEM_XFER_DATA_MAX, now);
	send_end(now);
}

/* ── Tests ────────────────────────────────────────────────────────────── */

void test_kind_and_capacity(void) {
	TEST_ASSERT_EQUAL_INT(2, TELEM_XFER_KIND_CERTIFICATE);
	TEST_ASSERT_EQUAL_INT(108, TELEM_XFER_CERT_SIZE);
	TEST_ASSERT_EQUAL_UINT8(TELEM_XFER_KIND_CERTIFICATE, s_sinks[0].kind);
	TEST_ASSERT_EQUAL_UINT32(TELEM_XFER_CERT_SIZE, s_sinks[0].capacity);
}

void test_valid_certificate_is_checked_stored_and_ok(void) {
	fw_update_start(&s_u, 0);
	transfer(TELEM_XFER_CERT_SIZE, 0);

	TEST_ASSERT_EQUAL_INT(4, s_sent_count);
	assert_result(0, XFER_READY, 0);
	assert_ack(1, 0, 0);
	assert_ack(2, TELEM_XFER_CERT_SIZE, telemetry_crc32(s_cert, TELEM_XFER_CERT_SIZE));
	assert_result(3, XFER_OK, 0);
	TEST_ASSERT_EQUAL_INT(1, s_fake.check_calls);
	TEST_ASSERT_EQUAL_UINT32(TELEM_XFER_CERT_SIZE, s_fake.check_len);
	TEST_ASSERT_EQUAL_UINT8_ARRAY(s_cert, s_fake.checked, TELEM_XFER_CERT_SIZE);
	TEST_ASSERT_EQUAL_INT(1, s_fake.save_calls);
	TEST_ASSERT_EQUAL_UINT8_ARRAY(s_cert, s_fake.saved, TELEM_XFER_CERT_SIZE);
	TEST_ASSERT_EQUAL(FW_UPDATE_DONE, fw_update_state(&s_u));
}

static void assert_refused(uint8_t check_result, int32_t err) {
	s_fake.check_result = check_result;
	fw_update_start(&s_u, 0);
	transfer(TELEM_XFER_CERT_SIZE, 0);

	assert_verdict(XFER_ERR_IMAGE, err);
	TEST_ASSERT_EQUAL_INT(0, s_fake.save_calls);
	TEST_ASSERT_EQUAL(FW_UPDATE_ABORT, fw_update_state(&s_u));
	assert_buffer_zeroed();
}

void test_wrong_device_is_an_image_error_and_stores_nothing(void) { assert_refused(TELEM_LICENSE_WRONG_DEVICE, 7); }

void test_bad_signature_is_an_image_error_and_stores_nothing(void) { assert_refused(TELEM_LICENSE_BAD_SIGNATURE, 6); }

void test_unknown_result_is_reported_as_verify_error(void) { assert_refused(TELEM_LICENSE_UNKNOWN, 8); }

void test_short_certificate_reaches_the_check_with_its_length(void) {
	s_fake.check_result = TELEM_LICENSE_BAD_LENGTH;
	fw_update_start(&s_u, 0);
	transfer(100, 0);

	TEST_ASSERT_EQUAL_UINT32(100, s_fake.check_len);
	assert_verdict(XFER_ERR_IMAGE, 3);
	TEST_ASSERT_EQUAL_INT(0, s_fake.save_calls);
}

void test_larger_than_a_certificate_is_too_large(void) {
	fw_update_start(&s_u, 0);
	send_begin(TELEM_XFER_CERT_SIZE + 1, 0);

	assert_verdict(XFER_ERR_TOO_LARGE, 0);
	TEST_ASSERT_EQUAL_INT(0, s_fake.check_calls);
	TEST_ASSERT_EQUAL_INT(0, s_fake.save_calls);
}

void test_sha256_mismatch_stores_nothing(void) {
	fw_update_start(&s_u, 0);
	send_begin(TELEM_XFER_CERT_SIZE, 0);
	s_cert[0] ^= 0xFF; /* after BEGIN's sha256 was taken */
	send_data(0, 60, 0);
	send_data(60, 48, 0);
	send_end(0);

	assert_verdict(XFER_ERR_SHA256, 0);
	TEST_ASSERT_EQUAL_INT(0, s_fake.save_calls);
	assert_buffer_zeroed();
}

void test_save_failure_is_a_flash_error(void) {
	s_fake.save_err = ESP_FAIL;
	fw_update_start(&s_u, 0);
	transfer(TELEM_XFER_CERT_SIZE, 0);

	assert_verdict(XFER_ERR_FLASH, ESP_FAIL);
	assert_buffer_zeroed();
}

void test_timeout_mid_transfer_then_a_second_attempt_works(void) {
	fw_update_start(&s_u, 100);
	send_begin(TELEM_XFER_CERT_SIZE, 100);
	send_data(0, 60, 100);

	fw_update_tick(&s_u, 3099);
	TEST_ASSERT_EQUAL(FW_UPDATE_RECEIVING, fw_update_state(&s_u));
	fw_update_tick(&s_u, 3100);
	assert_verdict(XFER_ERR_TIMEOUT, 0);
	TEST_ASSERT_EQUAL_INT(0, s_fake.save_calls);
	assert_buffer_zeroed();

	s_sent_count = 0;
	fw_update_start(&s_u, 4000);
	transfer(TELEM_XFER_CERT_SIZE, 4000);
	assert_verdict(XFER_OK, 0);
	TEST_ASSERT_EQUAL_INT(1, s_fake.save_calls);
	TEST_ASSERT_EQUAL_UINT8_ARRAY(s_cert, s_fake.saved, TELEM_XFER_CERT_SIZE);
}

void test_set_boot_needs_a_passed_check(void) {
	const fw_update_flash_ops_t *ops = &s_sinks[0].ops;
	TEST_ASSERT_EQUAL(ESP_OK, ops->begin(ops->user, TELEM_XFER_CERT_SIZE));
	TEST_ASSERT_EQUAL(ESP_OK, ops->write(ops->user, s_cert, TELEM_XFER_CERT_SIZE));
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, ops->set_boot(ops->user));
	TEST_ASSERT_EQUAL_INT(0, s_fake.save_calls);
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE, ops->write(ops->user, s_cert, 1));
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_kind_and_capacity);
	RUN_TEST(test_valid_certificate_is_checked_stored_and_ok);
	RUN_TEST(test_wrong_device_is_an_image_error_and_stores_nothing);
	RUN_TEST(test_bad_signature_is_an_image_error_and_stores_nothing);
	RUN_TEST(test_unknown_result_is_reported_as_verify_error);
	RUN_TEST(test_short_certificate_reaches_the_check_with_its_length);
	RUN_TEST(test_larger_than_a_certificate_is_too_large);
	RUN_TEST(test_sha256_mismatch_stores_nothing);
	RUN_TEST(test_save_failure_is_a_flash_error);
	RUN_TEST(test_timeout_mid_transfer_then_a_second_attempt_works);
	RUN_TEST(test_set_boot_needs_a_passed_check);
	return UNITY_END();
}
