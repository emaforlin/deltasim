/**
 * @file test_telemetry_consumer.c
 * @brief Unit tests for telemetry_consumer dispatch (session + electronics).
 */

#include "telemetry_consumer.h"
#include "telemetry_protocol.h"
#include "unity.h"
#include <string.h>

void setUp(void) { telemetry_consumer_init(); }
void tearDown(void) {}

/* ── Helpers ───────────────────────────────────────────────────────────── */

static void feed_packet(uint8_t type, const void *payload, uint8_t len) {
	telemetry_consumer_feed_byte(TELEMETRY_START_BYTE_1);
	telemetry_consumer_feed_byte(TELEMETRY_START_BYTE_2);
	telemetry_consumer_feed_byte(type);
	telemetry_consumer_feed_byte(len);

	const uint8_t *p = (const uint8_t *)payload;
	for (uint8_t i = 0; i < len; i++) {
		telemetry_consumer_feed_byte(p[i]);
	}

	/* CRC-8 over TYPE + LENGTH + PAYLOAD */
	uint8_t crc_buf[2 + TELEMETRY_MAX_PAYLOAD];
	crc_buf[0] = type;
	crc_buf[1] = len;
	if (len > 0) {
		memcpy(&crc_buf[2], payload, len);
	}
	uint8_t crc = telemetry_crc8(crc_buf, 2 + len);
	telemetry_consumer_feed_byte(crc);
}

/* ── Tests: session dispatch ───────────────────────────────────────────── */

void test_session_packet_dispatched(void) {
	telemetry_session_t ses = {0};
	ses.current_lap_time_ms = 65432;
	ses.best_lap_time_ms = 60000;
	ses.last_lap_time_ms = 61500;
	ses.current_lap = 5;
	ses.total_laps = 20;
	ses.position = 3;
	ses.total_cars = 24;

	feed_packet(TELEM_PKT_SESSION, &ses, sizeof(ses));

	telemetry_session_t out = {0};
	TEST_ASSERT_TRUE(telemetry_consumer_get_session(&out));
	TEST_ASSERT_EQUAL_UINT32(65432, out.current_lap_time_ms);
	TEST_ASSERT_EQUAL_UINT32(60000, out.best_lap_time_ms);
	TEST_ASSERT_EQUAL_UINT16(5, out.current_lap);
	TEST_ASSERT_EQUAL_INT16(3, out.position);
	TEST_ASSERT_EQUAL_INT16(24, out.total_cars);
}

void test_session_sets_new_timing_flag(void) {
	telemetry_session_t ses = {0};
	ses.position = 1;
	feed_packet(TELEM_PKT_SESSION, &ses, sizeof(ses));
	TEST_ASSERT_TRUE(telemetry_consumer_take_dirty() & DIRTY_SESSION);
	TEST_ASSERT_FALSE(telemetry_consumer_take_dirty() & DIRTY_SESSION);
}

/* ── Tests: session info dipatch ───────────────────────────────────────── */

void test_session_info_packet_dispatched(void) {
	telemetry_session_id_t sid = {
		.session_type = 1,
		.car_model = "test_car\0",
		.track_name = "test_track\0",
	};
	feed_packet(TELEM_PKT_SESSION_ID, &sid, sizeof(sid));

	telemetry_session_id_t out = {0};
	TEST_ASSERT_TRUE(telemetry_consumer_get_session_id(&out));
	TEST_ASSERT_EQUAL_UINT8(1, out.session_type);
	TEST_ASSERT_TRUE(strcmp(out.car_model, sid.car_model) == 0);
	TEST_ASSERT_TRUE(strcmp(out.track_name, sid.track_name) == 0);
}

/* ── Tests: electronics dispatch ───────────────────────────────────────── */

void test_electronics_packet_dispatched(void) {
	telemetry_electronics_t elec = {0};
	elec.abs_level = 5;
	elec.tc_level = 3;
	elec.engine_map = 2;
	elec.flags = TELEM_FLAG_ABS_ACTIVE | TELEM_FLAG_TC_ACTIVE;

	feed_packet(TELEM_PKT_ELECTRONICS, &elec, sizeof(elec));

	telemetry_electronics_t out = {0};
	TEST_ASSERT_TRUE(telemetry_consumer_get_electronics(&out));
	TEST_ASSERT_EQUAL_UINT8(5, out.abs_level);
	TEST_ASSERT_EQUAL_UINT8(3, out.tc_level);
	TEST_ASSERT_EQUAL_UINT8(2, out.engine_map);
	TEST_ASSERT_EQUAL_UINT8(TELEM_FLAG_ABS_ACTIVE | TELEM_FLAG_TC_ACTIVE, out.flags);
}

void test_electronics_sets_new_dashboard_flag(void) {
	telemetry_electronics_t elec = {0};
	elec.flags = TELEM_FLAG_PIT_LIMITER;
	feed_packet(TELEM_PKT_ELECTRONICS, &elec, sizeof(elec));
	TEST_ASSERT_TRUE(telemetry_consumer_take_dirty() & DIRTY_ELECTRONICS);
	TEST_ASSERT_FALSE(telemetry_consumer_take_dirty() & DIRTY_ELECTRONICS);
}

/* ── Tests: powertrain still works ─────────────────────────────────────── */

void test_powertrain_still_dispatched(void) {
	telemetry_powertrain_t pt = {0};
	pt.rpm = 6500;
	pt.gear = 4;
	pt.speed = 180.5f;

	feed_packet(TELEM_PKT_POWERTRAIN, &pt, sizeof(pt));

	telemetry_powertrain_t out = {0};
	TEST_ASSERT_TRUE(telemetry_consumer_get_powertrain(&out));
	TEST_ASSERT_EQUAL_UINT16(6500, out.rpm);
	TEST_ASSERT_EQUAL_INT8(4, out.gear);
}

/* ── Tests: unknown type still returns error ───────────────────────────── */

void test_unknown_type_returns_error(void) {
	uint8_t dummy = 0;
	telemetry_consumer_feed_byte(TELEMETRY_START_BYTE_1);
	telemetry_consumer_feed_byte(TELEMETRY_START_BYTE_2);
	telemetry_consumer_feed_byte(0xFF);
	telemetry_consumer_feed_byte(1);
	telemetry_consumer_feed_byte(dummy);

	uint8_t crc_buf[3] = {0xFF, 1, dummy};
	uint8_t crc = telemetry_crc8(crc_buf, 3);
	telemetry_status_t status = telemetry_consumer_feed_byte(crc);
	TEST_ASSERT_EQUAL(TELEM_ERR_UNKNOWN_TYPE, status);
}

/* ── Tests: snapshot counters ──────────────────────────────────────────── */

void test_snapshot_update_counts(void) {
	telemetry_session_t ses = {0};
	feed_packet(TELEM_PKT_SESSION, &ses, sizeof(ses));
	feed_packet(TELEM_PKT_SESSION, &ses, sizeof(ses));

	telemetry_electronics_t elec = {0};
	feed_packet(TELEM_PKT_ELECTRONICS, &elec, sizeof(elec));

	const telemetry_snapshot_t *snap = telemetry_consumer_get_snapshot();
	TEST_ASSERT_EQUAL_UINT32(2, snap->session_update_count);
	TEST_ASSERT_EQUAL_UINT32(1, snap->electronics_update_count);
}

/* ── Main ──────────────────────────────────────────────────────────────── */

int main(void) {
	UNITY_BEGIN();

	RUN_TEST(test_session_packet_dispatched);
	RUN_TEST(test_session_sets_new_timing_flag);
	RUN_TEST(test_electronics_packet_dispatched);
	RUN_TEST(test_electronics_sets_new_dashboard_flag);
	RUN_TEST(test_powertrain_still_dispatched);
	RUN_TEST(test_unknown_type_returns_error);
	RUN_TEST(test_snapshot_update_counts);

	return UNITY_END();
}
