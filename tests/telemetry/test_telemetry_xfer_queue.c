/**
 * @file test_telemetry_xfer_queue.c
 * @brief The consumer's XFER ring (#124): bulk-transfer frames are queued in
 *        arrival order, raw, for the update task to drain; nothing else.
 *
 * The consumer never interprets an XFER frame, not even its offset: a repeat or
 * a gap is libs/fw_update's call. Its own tests are in tests/fw_update/.
 */

#include "telemetry_consumer.h"
#include "telemetry_protocol.h"
#include "unity.h"
#include <string.h>

void setUp(void) { telemetry_consumer_init(); }
void tearDown(void) {}

/* Frame and feed one packet; returns the status of the last byte. */
static telemetry_status_t feed_frame(uint8_t type, const void *payload, uint8_t len) {
	uint8_t out[TELEMETRY_MAX_FRAME_SIZE];
	size_t n = telemetry_frame_build(type, payload, len, out, sizeof out);
	TEST_ASSERT_GREATER_THAN_size_t(0, n);
	telemetry_status_t last = TELEM_OK;
	for (size_t i = 0; i < n; i++) {
		last = telemetry_consumer_feed_byte(out[i]);
	}
	return last;
}

static void feed_data(uint32_t offset, uint8_t fill, uint8_t n_bytes) {
	telemetry_xfer_data_t d;
	memset(&d, fill, sizeof d);
	d.offset = offset;
	TEST_ASSERT_EQUAL(TELEM_PACKET_READY,
					  feed_frame(TELEM_PKT_XFER_DATA, &d, (uint8_t)(TELEM_XFER_DATA_HEADER + n_bytes)));
}

/* ── Tests ────────────────────────────────────────────────────────────── */

void test_empty_ring_gives_nothing(void) {
	telemetry_xfer_frame_t f;
	memset(&f, 0xEE, sizeof f);
	TEST_ASSERT_FALSE(telemetry_consumer_take_xfer(&f));
	TEST_ASSERT_EACH_EQUAL_HEX8(0xEE, &f, sizeof f);
	TEST_ASSERT_FALSE(telemetry_consumer_take_xfer(NULL));
}

void test_data_frame_comes_out_intact(void) {
	feed_data(4096, 0xA5, TELEM_XFER_DATA_MAX);

	telemetry_xfer_frame_t f;
	TEST_ASSERT_TRUE(telemetry_consumer_take_xfer(&f));
	TEST_ASSERT_EQUAL_HEX8(TELEM_PKT_XFER_DATA, f.type);
	TEST_ASSERT_EQUAL_UINT8(TELEMETRY_MAX_PAYLOAD, f.len);
	telemetry_xfer_data_t d;
	memcpy(&d, f.payload, sizeof d);
	TEST_ASSERT_EQUAL_UINT32(4096, d.offset);
	TEST_ASSERT_EACH_EQUAL_HEX8(0xA5, d.data, TELEM_XFER_DATA_MAX);
	TEST_ASSERT_FALSE(telemetry_consumer_take_xfer(&f));
	TEST_ASSERT_EQUAL_UINT32(1, telemetry_consumer_get_snapshot()->xfer_queued);
}

void test_order_is_kept_with_telemetry_in_between(void) {
	telemetry_xfer_begin_t begin;
	memset(&begin, 0, sizeof begin);
	begin.kind = TELEM_XFER_KIND_FIRMWARE;
	begin.size = 10;
	TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(TELEM_PKT_XFER_BEGIN, &begin, sizeof begin));

	telemetry_powertrain_t pt;
	memset(&pt, 0, sizeof pt);
	pt.rpm = 7200;
	TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(TELEM_PKT_POWERTRAIN, &pt, sizeof pt));

	feed_data(0, 0x11, 10);
	TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(TELEM_PKT_HEARTBEAT, NULL, 0));
	TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(TELEM_PKT_XFER_END, NULL, 0));
	TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(TELEM_PKT_XFER_ABORT, NULL, 0));

	const uint8_t expected[] = {TELEM_PKT_XFER_BEGIN, TELEM_PKT_XFER_DATA, TELEM_PKT_XFER_END, TELEM_PKT_XFER_ABORT};
	const uint8_t expected_len[] = {sizeof(telemetry_xfer_begin_t), TELEM_XFER_DATA_HEADER + 10, 0, 0};
	for (size_t i = 0; i < sizeof expected; i++) {
		telemetry_xfer_frame_t f;
		TEST_ASSERT_TRUE(telemetry_consumer_take_xfer(&f));
		TEST_ASSERT_EQUAL_HEX8(expected[i], f.type);
		TEST_ASSERT_EQUAL_UINT8(expected_len[i], f.len);
	}

	/* The telemetry between them still landed. */
	telemetry_powertrain_t out;
	TEST_ASSERT_TRUE(telemetry_consumer_get_powertrain(&out));
	TEST_ASSERT_EQUAL_UINT16(7200, out.rpm);
}

void test_repeated_frames_are_all_queued(void) {
	/* No (type, offset) dedupe here, unlike system commands: libs/fw_update
	 * decides what a repeated offset means. */
	feed_data(0, 0x22, 8);
	feed_data(0, 0x22, 8);

	telemetry_xfer_frame_t f;
	TEST_ASSERT_TRUE(telemetry_consumer_take_xfer(&f));
	TEST_ASSERT_TRUE(telemetry_consumer_take_xfer(&f));
	TEST_ASSERT_FALSE(telemetry_consumer_take_xfer(&f));
}

void test_full_ring_drops_the_newest_and_counts_it(void) {
	for (uint32_t i = 0; i < TELEM_XFER_QUEUE_DEPTH; i++) {
		feed_data(i * TELEM_XFER_DATA_MAX, (uint8_t)i, TELEM_XFER_DATA_MAX);
	}
	feed_data(999, 0xFF, 1); /* no room */

	const telemetry_snapshot_t *s = telemetry_consumer_get_snapshot();
	TEST_ASSERT_EQUAL_UINT32(TELEM_XFER_QUEUE_DEPTH, s->xfer_queued);
	TEST_ASSERT_EQUAL_UINT32(1, s->xfer_dropped);

	telemetry_xfer_frame_t f;
	for (uint32_t i = 0; i < TELEM_XFER_QUEUE_DEPTH; i++) {
		TEST_ASSERT_TRUE(telemetry_consumer_take_xfer(&f));
		telemetry_xfer_data_t d;
		memcpy(&d, f.payload, sizeof d);
		TEST_ASSERT_EQUAL_UINT32(i * TELEM_XFER_DATA_MAX, d.offset);
	}
	TEST_ASSERT_FALSE(telemetry_consumer_take_xfer(&f));
}

void test_ring_wraps_around(void) {
	telemetry_xfer_frame_t f;
	for (uint32_t i = 0; i < 3 * TELEM_XFER_QUEUE_DEPTH; i++) {
		feed_data(i, 0x33, 1);
		TEST_ASSERT_TRUE(telemetry_consumer_take_xfer(&f));
		telemetry_xfer_data_t d;
		memcpy(&d, f.payload, sizeof d);
		TEST_ASSERT_EQUAL_UINT32(i, d.offset);
	}
	TEST_ASSERT_EQUAL_UINT32(0, telemetry_consumer_get_snapshot()->xfer_dropped);
}

void test_clear_empties_the_ring(void) {
	feed_data(0, 0x44, 4);
	feed_data(4, 0x44, 4);
	telemetry_consumer_clear_xfer();

	telemetry_xfer_frame_t f;
	TEST_ASSERT_FALSE(telemetry_consumer_take_xfer(&f));
	feed_data(8, 0x44, 4);
	TEST_ASSERT_TRUE(telemetry_consumer_take_xfer(&f));
	TEST_ASSERT_FALSE(telemetry_consumer_take_xfer(&f));
}

void test_space_counts_the_free_slots(void) {
	TEST_ASSERT_EQUAL_UINT32(TELEM_XFER_QUEUE_DEPTH, telemetry_consumer_xfer_space());
	feed_data(0, 0x55, 4);
	feed_data(4, 0x55, 4);
	TEST_ASSERT_EQUAL_UINT32(TELEM_XFER_QUEUE_DEPTH - 2, telemetry_consumer_xfer_space());

	for (uint32_t i = 2; i < TELEM_XFER_QUEUE_DEPTH + 1; i++) {
		feed_data(i * 4, 0x55, 4); /* the last one is dropped */
	}
	TEST_ASSERT_EQUAL_UINT32(0, telemetry_consumer_xfer_space());

	telemetry_xfer_frame_t f;
	TEST_ASSERT_TRUE(telemetry_consumer_take_xfer(&f));
	TEST_ASSERT_EQUAL_UINT32(1, telemetry_consumer_xfer_space());
	telemetry_consumer_clear_xfer();
	TEST_ASSERT_EQUAL_UINT32(TELEM_XFER_QUEUE_DEPTH, telemetry_consumer_xfer_space());
}

void test_dash_to_host_xfer_types_are_unknown_here(void) {
	const telemetry_xfer_ack_t ack = {0, 0};
	TEST_ASSERT_EQUAL(TELEM_ERR_UNKNOWN_TYPE, feed_frame(TELEM_PKT_XFER_ACK, &ack, sizeof ack));
	const telemetry_xfer_result_t res = {XFER_OK, 0};
	TEST_ASSERT_EQUAL(TELEM_ERR_UNKNOWN_TYPE, feed_frame(TELEM_PKT_XFER_RESULT, &res, sizeof res));

	telemetry_xfer_frame_t f;
	TEST_ASSERT_FALSE(telemetry_consumer_take_xfer(&f));
}

void test_enter_update_is_a_known_command(void) {
	const uint8_t cmd[TELEM_CMD_HEADER_SIZE + 4] = {SYS_CMD_ENTER_UPDATE, 1, 0x00, 0x10, 0x0E, 0x00};
	TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(TELEM_PKT_SYSTEM, cmd, sizeof cmd));
	TEST_ASSERT_EQUAL_UINT32(1, telemetry_consumer_get_snapshot()->commands_queued);
	TEST_ASSERT_EQUAL_UINT32(0, telemetry_consumer_get_snapshot()->commands_unknown);
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_empty_ring_gives_nothing);
	RUN_TEST(test_data_frame_comes_out_intact);
	RUN_TEST(test_order_is_kept_with_telemetry_in_between);
	RUN_TEST(test_repeated_frames_are_all_queued);
	RUN_TEST(test_full_ring_drops_the_newest_and_counts_it);
	RUN_TEST(test_ring_wraps_around);
	RUN_TEST(test_clear_empties_the_ring);
	RUN_TEST(test_space_counts_the_free_slots);
	RUN_TEST(test_dash_to_host_xfer_types_are_unknown_here);
	RUN_TEST(test_enter_update_is_a_known_command);
	return UNITY_END();
}
