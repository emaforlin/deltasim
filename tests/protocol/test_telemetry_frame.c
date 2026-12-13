/**
 * @file test_telemetry_frame.c
 * @brief telemetry_frame_build(), the protocol version and the DEVICE_INFO layout (#122).
 *
 * The frame builder is the one both directions share: the exporter packs host -> dash
 * frames with it, the firmware packs DEVICE_INFO with it. Feeding its output to the
 * firmware's consumer checks it against the parser that already reads the wire.
 */

#include "telemetry_consumer.h"
#include "telemetry_protocol.h"
#include "unity.h"
#include <stddef.h>
#include <string.h>

void setUp(void) { telemetry_consumer_init(); }
void tearDown(void) {}

/* ── Version and layout ───────────────────────────────────────────────── */

/* 1.2: the licence state, the MAC and the certificate (#164). */
void test_protocol_version_is_1_2(void) {
	TEST_ASSERT_EQUAL_INT(1, TELEM_PROTOCOL_MAJOR);
	TEST_ASSERT_EQUAL_INT(2, TELEM_PROTOCOL_MINOR);
}

void test_dash_to_host_types_start_at_0x20(void) {
	TEST_ASSERT_EQUAL_HEX8(0x20, TELEM_PKT_DASH_TO_HOST_MIN);
	TEST_ASSERT_EQUAL_HEX8(0x20, TELEM_PKT_DEVICE_INFO);
	TEST_ASSERT_TRUE(TELEM_PKT_DEVICE_INFO >= TELEM_PKT_DASH_TO_HOST_MIN);
	TEST_ASSERT_EQUAL_HEX8(0x07, SYS_CMD_GET_INFO);
	TEST_ASSERT_EQUAL_HEX8(0x23, TELEM_PKT_DEVICE_CERT);
	TEST_ASSERT_TRUE(TELEM_PKT_DEVICE_CERT >= TELEM_PKT_DASH_TO_HOST_MIN);
	TEST_ASSERT_EQUAL_HEX8(0x09, SYS_CMD_GET_CERT);
}

void test_device_info_layout(void) {
	TEST_ASSERT_EQUAL_size_t(45, sizeof(telemetry_device_info_t));
	TEST_ASSERT_EQUAL_size_t(0, offsetof(telemetry_device_info_t, proto_major));
	TEST_ASSERT_EQUAL_size_t(1, offsetof(telemetry_device_info_t, proto_minor));
	TEST_ASSERT_EQUAL_size_t(2, offsetof(telemetry_device_info_t, skin_schema));
	TEST_ASSERT_EQUAL_size_t(3, offsetof(telemetry_device_info_t, layout));
	TEST_ASSERT_EQUAL_size_t(4, offsetof(telemetry_device_info_t, running_slot));
	TEST_ASSERT_EQUAL_size_t(5, offsetof(telemetry_device_info_t, flags));
	TEST_ASSERT_EQUAL_size_t(6, offsetof(telemetry_device_info_t, fw_version));
	TEST_ASSERT_EQUAL_size_t(32, sizeof(((telemetry_device_info_t *)0)->fw_version));
	TEST_ASSERT_EQUAL_HEX8(0x01, TELEM_DEVINFO_FLAG_ROLLED_BACK);
	TEST_ASSERT_EQUAL_HEX8(0x02, TELEM_DEVINFO_FLAG_PENDING_VERIFY);
	TEST_ASSERT_EQUAL_INT(1, TELEM_DEVINFO_LAYOUT_AB_OTA);
	TEST_ASSERT_EQUAL_INT(2, TELEM_DEVINFO_LAYOUT_AB_OTA_KEYS);
	/* 1.2, appended after the 38 bytes every older reader knows. */
	TEST_ASSERT_EQUAL_INT(38, TELEM_DEVINFO_MIN_PAYLOAD);
	TEST_ASSERT_EQUAL_size_t(38, offsetof(telemetry_device_info_t, license_state));
	TEST_ASSERT_EQUAL_size_t(39, offsetof(telemetry_device_info_t, mac));
	TEST_ASSERT_EQUAL_size_t(6, sizeof(((telemetry_device_info_t *)0)->mac));
	TEST_ASSERT_EQUAL_HEX8(0x04, TELEM_DEVINFO_FLAG_HARDENED);
	TEST_ASSERT_EQUAL_INT(0, TELEM_LICENSE_UNKNOWN);
	TEST_ASSERT_EQUAL_INT(1, TELEM_LICENSE_VALID);
	TEST_ASSERT_EQUAL_INT(2, TELEM_LICENSE_MISSING);
	TEST_ASSERT_EQUAL_INT(3, TELEM_LICENSE_BAD_LENGTH);
	TEST_ASSERT_EQUAL_INT(4, TELEM_LICENSE_UNKNOWN_VERSION);
	TEST_ASSERT_EQUAL_INT(5, TELEM_LICENSE_UNKNOWN_KEY);
	TEST_ASSERT_EQUAL_INT(6, TELEM_LICENSE_BAD_SIGNATURE);
	TEST_ASSERT_EQUAL_INT(7, TELEM_LICENSE_WRONG_DEVICE);
	TEST_ASSERT_EQUAL_INT(8, TELEM_LICENSE_VERIFY_ERROR);
	TEST_ASSERT_EQUAL_INT(9, TELEM_LICENSE_STORAGE_ERROR);
}

void test_device_cert_layout(void) {
	TEST_ASSERT_EQUAL_size_t(0, offsetof(telemetry_device_cert_t, part));
	TEST_ASSERT_EQUAL_size_t(1, offsetof(telemetry_device_cert_t, parts));
	TEST_ASSERT_EQUAL_size_t(2, offsetof(telemetry_device_cert_t, data));
	TEST_ASSERT_EQUAL_INT(62, TELEM_DEVCERT_DATA_MAX);
	TEST_ASSERT_EQUAL_size_t(64, sizeof(telemetry_device_cert_t));

	const telemetry_device_cert_t cert = {.part = 0, .parts = 2};
	uint8_t out[TELEMETRY_MAX_FRAME_SIZE];
	TEST_ASSERT_EQUAL_size_t(69, telemetry_frame_build(TELEM_PKT_DEVICE_CERT, &cert, 64, out, sizeof out));
}

/* Read out of fw.bin by the hosts, tools/xfer_send.py included (#157). */
void test_image_desc_layout(void) {
	TEST_ASSERT_EQUAL_INT(24 + 8 + 256, TELEM_IMAGE_DESC_OFFSET);
	TEST_ASSERT_EQUAL_size_t(8, sizeof(telemetry_image_desc_t));
	TEST_ASSERT_EQUAL_size_t(0, offsetof(telemetry_image_desc_t, magic));
	TEST_ASSERT_EQUAL_size_t(4, offsetof(telemetry_image_desc_t, layout));
	const uint32_t magic = TELEM_IMAGE_DESC_MAGIC;
	TEST_ASSERT_EQUAL_MEMORY("DASH", &magic, 4);
}

/* ── telemetry_frame_build() ──────────────────────────────────────────── */

void test_frame_build_writes_header_payload_and_crc(void) {
	const uint8_t payload[3] = {0x10, 0x20, 0x30};
	uint8_t out[TELEMETRY_MAX_FRAME_SIZE];
	size_t n = telemetry_frame_build(0x21, payload, sizeof payload, out, sizeof out);

	TEST_ASSERT_EQUAL_size_t(TELEMETRY_HEADER_SIZE + 3 + TELEMETRY_CRC_SIZE, n);
	TEST_ASSERT_EQUAL_HEX8(TELEMETRY_START_BYTE_1, out[0]);
	TEST_ASSERT_EQUAL_HEX8(TELEMETRY_START_BYTE_2, out[1]);
	TEST_ASSERT_EQUAL_HEX8(0x21, out[2]);
	TEST_ASSERT_EQUAL_UINT8(3, out[3]);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(payload, &out[4], 3);
	TEST_ASSERT_EQUAL_HEX8(telemetry_crc8(&out[2], 2 + 3), out[7]);
}

void test_frame_build_empty_payload(void) {
	uint8_t out[TELEMETRY_MAX_FRAME_SIZE];
	size_t n = telemetry_frame_build(TELEM_PKT_HEARTBEAT, NULL, 0, out, sizeof out);

	TEST_ASSERT_EQUAL_size_t(TELEMETRY_HEADER_SIZE + TELEMETRY_CRC_SIZE, n);
	TEST_ASSERT_EQUAL_UINT8(0, out[3]);
	TEST_ASSERT_EQUAL_HEX8(telemetry_crc8(&out[2], 2), out[4]);
}

void test_frame_build_largest_payload_fits_max_frame(void) {
	uint8_t payload[TELEMETRY_MAX_PAYLOAD];
	memset(payload, 0x5A, sizeof payload);
	uint8_t out[TELEMETRY_MAX_FRAME_SIZE];

	TEST_ASSERT_EQUAL_size_t(TELEMETRY_MAX_FRAME_SIZE,
							 telemetry_frame_build(0x20, payload, TELEMETRY_MAX_PAYLOAD, out, sizeof out));
}

void test_frame_build_rejects_oversized_payload(void) {
	uint8_t payload[TELEMETRY_MAX_PAYLOAD + 1] = {0};
	uint8_t out[TELEMETRY_MAX_FRAME_SIZE + 1];

	TEST_ASSERT_EQUAL_size_t(0, telemetry_frame_build(0x20, payload, TELEMETRY_MAX_PAYLOAD + 1, out, sizeof out));
}

void test_frame_build_rejects_small_output_and_leaves_it_untouched(void) {
	const uint8_t payload[4] = {1, 2, 3, 4};
	uint8_t out[TELEMETRY_HEADER_SIZE + 4]; /* one byte short: no room for the CRC */
	memset(out, 0xEE, sizeof out);

	TEST_ASSERT_EQUAL_size_t(0, telemetry_frame_build(0x20, payload, sizeof payload, out, sizeof out));
	TEST_ASSERT_EACH_EQUAL_HEX8(0xEE, out, sizeof out);
}

/* The firmware's parser accepts what the builder packs: same CRC, same framing.
 * The dash expects no DEVICE_INFO, so it reports the type as unknown, not a CRC error. */
void test_device_info_frame_passes_the_consumer_crc(void) {
	telemetry_device_info_t info;
	memset(&info, 0, sizeof info);
	info.proto_major = TELEM_PROTOCOL_MAJOR;
	strcpy(info.fw_version, "1.2.3");
	uint8_t out[TELEMETRY_MAX_FRAME_SIZE];
	size_t n = telemetry_frame_build(TELEM_PKT_DEVICE_INFO, &info, sizeof info, out, sizeof out);
	TEST_ASSERT_GREATER_THAN_size_t(0, n);

	telemetry_status_t last = TELEM_OK;
	for (size_t i = 0; i < n; i++) {
		last = telemetry_consumer_feed_byte(out[i]);
	}
	TEST_ASSERT_EQUAL(TELEM_ERR_UNKNOWN_TYPE, last);
}

void test_system_command_frame_reaches_the_queue(void) {
	const uint8_t payload[TELEM_CMD_HEADER_SIZE] = {SYS_CMD_GET_INFO, 9};
	uint8_t out[TELEMETRY_MAX_FRAME_SIZE];
	size_t n = telemetry_frame_build(TELEM_PKT_SYSTEM, payload, sizeof payload, out, sizeof out);
	for (size_t i = 0; i < n; i++) {
		telemetry_consumer_feed_byte(out[i]);
	}

	telemetry_command_t cmd;
	TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
	TEST_ASSERT_EQUAL_HEX8(SYS_CMD_GET_INFO, cmd.command);
	TEST_ASSERT_EQUAL_UINT8(9, cmd.seq);
	TEST_ASSERT_EQUAL_UINT8(0, cmd.arg_len);
	TEST_ASSERT_EQUAL_UINT32(0, telemetry_consumer_get_snapshot()->commands_unknown);
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_protocol_version_is_1_2);
	RUN_TEST(test_dash_to_host_types_start_at_0x20);
	RUN_TEST(test_device_info_layout);
	RUN_TEST(test_device_cert_layout);
	RUN_TEST(test_image_desc_layout);
	RUN_TEST(test_frame_build_writes_header_payload_and_crc);
	RUN_TEST(test_frame_build_empty_payload);
	RUN_TEST(test_frame_build_largest_payload_fits_max_frame);
	RUN_TEST(test_frame_build_rejects_oversized_payload);
	RUN_TEST(test_frame_build_rejects_small_output_and_leaves_it_untouched);
	RUN_TEST(test_device_info_frame_passes_the_consumer_crc);
	RUN_TEST(test_system_command_frame_reaches_the_queue);
	return UNITY_END();
}
