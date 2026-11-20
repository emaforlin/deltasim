/**
 * @file test_xfer_protocol.c
 * @brief The XFER bulk transfer's wire types (#124): packet types, payload layouts,
 *        constants and telemetry_crc32().
 *
 * The exporter's sender (#125) and tools/xfer_send.py build these payloads by
 * offset, so every layout is pinned here, as test_telemetry_frame.c pins DEVICE_INFO.
 */

#include "telemetry_consumer.h"
#include "telemetry_protocol.h"
#include "unity.h"
#include <stddef.h>
#include <string.h>

void setUp(void) { telemetry_consumer_init(); }
void tearDown(void) {}

/* ── Types and commands ───────────────────────────────────────────────── */

void test_host_to_dash_xfer_types(void) {
	TEST_ASSERT_EQUAL_HEX8(0x11, TELEM_PKT_XFER_BEGIN);
	TEST_ASSERT_EQUAL_HEX8(0x12, TELEM_PKT_XFER_DATA);
	TEST_ASSERT_EQUAL_HEX8(0x13, TELEM_PKT_XFER_END);
	TEST_ASSERT_EQUAL_HEX8(0x14, TELEM_PKT_XFER_ABORT);
	TEST_ASSERT_TRUE(TELEM_PKT_XFER_ABORT < TELEM_PKT_DASH_TO_HOST_MIN);
}

void test_dash_to_host_xfer_types(void) {
	TEST_ASSERT_EQUAL_HEX8(0x21, TELEM_PKT_XFER_ACK);
	TEST_ASSERT_EQUAL_HEX8(0x22, TELEM_PKT_XFER_RESULT);
	TEST_ASSERT_TRUE(TELEM_PKT_XFER_ACK >= TELEM_PKT_DASH_TO_HOST_MIN);
}

void test_enter_update_command(void) { TEST_ASSERT_EQUAL_HEX8(0x08, SYS_CMD_ENTER_UPDATE); }

void test_xfer_constants(void) {
	TEST_ASSERT_EQUAL_INT(1, TELEM_XFER_KIND_FIRMWARE);
	TEST_ASSERT_EQUAL_INT(4096, TELEM_XFER_BLOCK_SIZE);
	TEST_ASSERT_EQUAL_INT(2, TELEM_XFER_WINDOW_BLOCKS);
	TEST_ASSERT_EQUAL_INT(3000, TELEM_XFER_TIMEOUT_MS);
	TEST_ASSERT_EQUAL_INT(60, TELEM_XFER_DATA_MAX);
}

void test_xfer_status_values(void) {
	TEST_ASSERT_EQUAL_INT(0, XFER_OK);
	TEST_ASSERT_EQUAL_INT(1, XFER_READY);
	/* Every failure has its own value, above READY. */
	const int errs[] = {XFER_ERR_SHA256,	XFER_ERR_SHORT,	  XFER_ERR_TOO_LARGE, XFER_ERR_RESTARTED,
						XFER_ERR_ABORTED,	XFER_ERR_TIMEOUT, XFER_ERR_FLASH,	  XFER_ERR_IMAGE,
						XFER_ERR_PROTOCOL};
	const size_t n = sizeof errs / sizeof errs[0];
	for (size_t i = 0; i < n; i++) {
		TEST_ASSERT_GREATER_THAN_INT(XFER_READY, errs[i]);
		for (size_t j = i + 1; j < n; j++) {
			TEST_ASSERT_NOT_EQUAL_INT(errs[i], errs[j]);
		}
	}
}

/* ── Payload layouts ──────────────────────────────────────────────────── */

void test_xfer_begin_layout(void) {
	TEST_ASSERT_EQUAL_size_t(53, sizeof(telemetry_xfer_begin_t));
	TEST_ASSERT_EQUAL_size_t(0, offsetof(telemetry_xfer_begin_t, kind));
	TEST_ASSERT_EQUAL_size_t(1, offsetof(telemetry_xfer_begin_t, size));
	TEST_ASSERT_EQUAL_size_t(5, offsetof(telemetry_xfer_begin_t, sha256));
	TEST_ASSERT_EQUAL_size_t(37, offsetof(telemetry_xfer_begin_t, version));
	TEST_ASSERT_EQUAL_size_t(32, sizeof(((telemetry_xfer_begin_t *)0)->sha256));
	TEST_ASSERT_EQUAL_size_t(16, sizeof(((telemetry_xfer_begin_t *)0)->version));
}

void test_xfer_data_layout_fills_the_payload_cap(void) {
	TEST_ASSERT_EQUAL_size_t(0, offsetof(telemetry_xfer_data_t, offset));
	TEST_ASSERT_EQUAL_size_t(TELEM_XFER_DATA_HEADER, offsetof(telemetry_xfer_data_t, data));
	TEST_ASSERT_EQUAL_size_t(TELEM_XFER_DATA_MAX, sizeof(((telemetry_xfer_data_t *)0)->data));
	TEST_ASSERT_EQUAL_size_t(TELEMETRY_MAX_PAYLOAD, sizeof(telemetry_xfer_data_t));
}

void test_xfer_ack_layout(void) {
	TEST_ASSERT_EQUAL_size_t(8, sizeof(telemetry_xfer_ack_t));
	TEST_ASSERT_EQUAL_size_t(0, offsetof(telemetry_xfer_ack_t, next_offset));
	TEST_ASSERT_EQUAL_size_t(4, offsetof(telemetry_xfer_ack_t, block_crc32));
}

void test_xfer_result_layout(void) {
	TEST_ASSERT_EQUAL_size_t(5, sizeof(telemetry_xfer_result_t));
	TEST_ASSERT_EQUAL_size_t(0, offsetof(telemetry_xfer_result_t, status));
	TEST_ASSERT_EQUAL_size_t(1, offsetof(telemetry_xfer_result_t, err));
}

void test_full_data_frame_is_the_largest_frame(void) {
	telemetry_xfer_data_t data;
	memset(&data, 0x5A, sizeof data);
	data.offset = 4096;
	uint8_t out[TELEMETRY_MAX_FRAME_SIZE];
	size_t n = telemetry_frame_build(TELEM_PKT_XFER_DATA, &data, sizeof data, out, sizeof out);
	TEST_ASSERT_EQUAL_size_t(TELEMETRY_MAX_FRAME_SIZE, n);
	/* little-endian offset right after the header */
	TEST_ASSERT_EQUAL_HEX8(0x00, out[4]);
	TEST_ASSERT_EQUAL_HEX8(0x10, out[5]);
	TEST_ASSERT_EQUAL_HEX8(0x00, out[6]);
	TEST_ASSERT_EQUAL_HEX8(0x00, out[7]);
}

/* ── telemetry_crc32() ────────────────────────────────────────────────── */

void test_crc32_check_value(void) {
	/* CRC-32/ISO-HDLC check value */
	const char *s = "123456789";
	TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, telemetry_crc32((const uint8_t *)s, strlen(s)));
}

void test_crc32_empty_input_is_zero(void) { TEST_ASSERT_EQUAL_HEX32(0x00000000u, telemetry_crc32(NULL, 0)); }

void test_crc32_full_block(void) {
	/* A whole 4 KB block: what an ACK carries. 4096 zero bytes. */
	static uint8_t block[TELEM_XFER_BLOCK_SIZE];
	memset(block, 0, sizeof block);
	TEST_ASSERT_EQUAL_HEX32(0xC71C0011u, telemetry_crc32(block, sizeof block));
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_host_to_dash_xfer_types);
	RUN_TEST(test_dash_to_host_xfer_types);
	RUN_TEST(test_enter_update_command);
	RUN_TEST(test_xfer_constants);
	RUN_TEST(test_xfer_status_values);
	RUN_TEST(test_xfer_begin_layout);
	RUN_TEST(test_xfer_data_layout_fills_the_payload_cap);
	RUN_TEST(test_xfer_ack_layout);
	RUN_TEST(test_xfer_result_layout);
	RUN_TEST(test_full_data_frame_is_the_largest_frame);
	RUN_TEST(test_crc32_check_value);
	RUN_TEST(test_crc32_empty_input_is_zero);
	RUN_TEST(test_crc32_full_block);
	return UNITY_END();
}
