/**
 * @file test_telemetry_consumer.c
 * @brief Unit tests for telemetry_consumer dispatch (session + electronics).
 */

#include "telemetry_consumer.h"
#include "telemetry_protocol.h"
#include "unity.h"
#include <math.h>
#include <stddef.h>
#include <string.h>

void setUp(void) { telemetry_consumer_init(); }
void tearDown(void) {}

/* ── Helpers ───────────────────────────────────────────────────────────── */

static telemetry_status_t feed_packet(uint8_t type, const void *payload, uint8_t len) {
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
	return telemetry_consumer_feed_byte(crc);
}

/* Build and feed a TELEM_PKT_SYSTEM frame: [CMD][SEQ][ARGS…] */
static telemetry_status_t feed_command(uint8_t cmd, uint8_t seq, const uint8_t *args, uint8_t arg_len) {
	uint8_t payload[TELEMETRY_MAX_PAYLOAD];
	payload[0] = cmd;
	payload[1] = seq;
	if (arg_len > 0) {
		memcpy(&payload[TELEM_CMD_HEADER_SIZE], args, arg_len);
	}
	return feed_packet(TELEM_PKT_SYSTEM, payload, (uint8_t)(TELEM_CMD_HEADER_SIZE + arg_len));
}

static telemetry_status_t feed_command_no_args(uint8_t cmd, uint8_t seq) { return feed_command(cmd, seq, NULL, 0); }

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

/* ── Tests: payloads of another layout ─────────────────────────────────── */

/* An exporter or .trec recording from before #107 sends the session without
 * predicted_lap_time_ms. Every field it carries must land where it belongs, and
 * the one it lacks reads as 0, the wire's "unavailable". */
void test_session_old_layout_is_accepted_and_zero_filled(void) {
	telemetry_session_t ses = {0};
	ses.delta_time_ms = -250;
	ses.best_lap_time_ms = 91234;
	ses.last_sector_time_ms = 30500;
	ses.current_lap = 7;
	ses.total_cars = 24;
	ses.predicted_lap_time_ms = 0xDEADBEEFu; /* past the old layout: not sent */

	TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_packet(TELEM_PKT_SESSION, &ses, TELEM_SESSION_MIN_PAYLOAD));

	telemetry_session_t out = {0};
	TEST_ASSERT_TRUE(telemetry_consumer_get_session(&out));
	TEST_ASSERT_EQUAL_INT16(-250, out.delta_time_ms);
	TEST_ASSERT_EQUAL_UINT32(91234, out.best_lap_time_ms);
	TEST_ASSERT_EQUAL_UINT32(30500, out.last_sector_time_ms);
	TEST_ASSERT_EQUAL_UINT16(7, out.current_lap);
	TEST_ASSERT_EQUAL_INT16(24, out.total_cars);
	TEST_ASSERT_EQUAL_UINT32(0, out.predicted_lap_time_ms);
}

/* A short packet after a full one must not keep the full one's predicted lap:
 * the dash would go on showing it with no sign that it is stale. */
void test_session_old_layout_clears_a_previous_predicted_lap(void) {
	telemetry_session_t ses = {0};
	ses.predicted_lap_time_ms = 91560;
	feed_packet(TELEM_PKT_SESSION, &ses, sizeof(ses));
	feed_packet(TELEM_PKT_SESSION, &ses, TELEM_SESSION_MIN_PAYLOAD);

	telemetry_session_t out = {0};
	TEST_ASSERT_TRUE(telemetry_consumer_get_session(&out));
	TEST_ASSERT_EQUAL_UINT32(0, out.predicted_lap_time_ms);
}

void test_session_shorter_than_old_layout_is_dropped(void) {
	telemetry_session_t ses = {0};
	feed_packet(TELEM_PKT_SESSION, &ses, TELEM_SESSION_MIN_PAYLOAD - 1);

	telemetry_session_t out = {0};
	TEST_ASSERT_FALSE(telemetry_consumer_get_session(&out));
}

/* A newer exporter may append fields this firmware does not know yet: the
 * known ones still land, and the extra bytes are ignored. */
void test_session_longer_payload_keeps_known_fields(void) {
	telemetry_session_t ses = {0};
	ses.total_cars = 24;
	ses.predicted_lap_time_ms = 91560;
	uint8_t payload[sizeof(telemetry_session_t) + 4];
	memcpy(payload, &ses, sizeof(ses));
	memset(payload + sizeof(ses), 0xAB, 4);

	feed_packet(TELEM_PKT_SESSION, payload, sizeof(payload));

	telemetry_session_t out = {0};
	TEST_ASSERT_TRUE(telemetry_consumer_get_session(&out));
	TEST_ASSERT_EQUAL_INT16(24, out.total_cars);
	TEST_ASSERT_EQUAL_UINT32(91560, out.predicted_lap_time_ms);
}

/* Same as the session case: before #107 electronics had no tc_cut. engine_map
 * and flags are the fields a moved offset would swap. */
void test_electronics_old_layout_is_accepted_and_zero_filled(void) {
	telemetry_electronics_t elec = {0};
	elec.tc_level = 3;
	elec.engine_map = 4;
	elec.flags = TELEM_FLAG_HEADLIGHTS;
	elec.brake_temp[3] = 412.5f;
	elec.tc_cut = 9; /* past the old layout: not sent */

	TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_packet(TELEM_PKT_ELECTRONICS, &elec, TELEM_ELECTRONICS_MIN_PAYLOAD));

	telemetry_electronics_t out = {0};
	TEST_ASSERT_TRUE(telemetry_consumer_get_electronics(&out));
	TEST_ASSERT_EQUAL_UINT8(3, out.tc_level);
	TEST_ASSERT_EQUAL_UINT8(4, out.engine_map);
	TEST_ASSERT_EQUAL_UINT8(TELEM_FLAG_HEADLIGHTS, out.flags);
	TEST_ASSERT_EQUAL_FLOAT(412.5f, out.brake_temp[3]);
	TEST_ASSERT_EQUAL_UINT8(0, out.tc_cut);
}

void test_electronics_shorter_than_old_layout_is_dropped(void) {
	telemetry_electronics_t elec = {0};
	feed_packet(TELEM_PKT_ELECTRONICS, &elec, TELEM_ELECTRONICS_MIN_PAYLOAD - 1);

	telemetry_electronics_t out = {0};
	TEST_ASSERT_FALSE(telemetry_consumer_get_electronics(&out));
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

/* Before #110 powertrain had no fuel_used. An old exporter or .trec recording
 * must keep driving every powertrain widget, and fuel_used, for which 0 is a
 * reading, must read as no value rather than "nothing used". */
void test_powertrain_old_layout_is_accepted_and_fuel_used_is_none(void) {
	telemetry_powertrain_t pt = {0};
	pt.gear = 3;
	pt.rpm = 7100;
	pt.fuel_remaining = 42.5f;
	pt.oil_temp = 104.0f;
	pt.fuel_used = 9.5f; /* past the old layout: not sent */

	TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_packet(TELEM_PKT_POWERTRAIN, &pt, TELEM_POWERTRAIN_MIN_PAYLOAD));

	telemetry_powertrain_t out = {0};
	TEST_ASSERT_TRUE(telemetry_consumer_get_powertrain(&out));
	TEST_ASSERT_EQUAL_INT8(3, out.gear);
	TEST_ASSERT_EQUAL_UINT16(7100, out.rpm);
	TEST_ASSERT_EQUAL_FLOAT(42.5f, out.fuel_remaining);
	TEST_ASSERT_EQUAL_FLOAT(104.0f, out.oil_temp);
	TEST_ASSERT_TRUE(isnan(out.fuel_used));
}

/* A short packet after a full one must not keep the full one's fuel_used. */
void test_powertrain_old_layout_clears_a_previous_fuel_used(void) {
	telemetry_powertrain_t pt = {0};
	pt.fuel_used = 9.5f;
	feed_packet(TELEM_PKT_POWERTRAIN, &pt, sizeof(pt));
	feed_packet(TELEM_PKT_POWERTRAIN, &pt, TELEM_POWERTRAIN_MIN_PAYLOAD);

	telemetry_powertrain_t out = {0};
	TEST_ASSERT_TRUE(telemetry_consumer_get_powertrain(&out));
	TEST_ASSERT_TRUE(isnan(out.fuel_used));
}

void test_powertrain_shorter_than_old_layout_is_dropped(void) {
	telemetry_powertrain_t pt = {0};
	feed_packet(TELEM_PKT_POWERTRAIN, &pt, TELEM_POWERTRAIN_MIN_PAYLOAD - 1);

	telemetry_powertrain_t out = {0};
	TEST_ASSERT_FALSE(telemetry_consumer_get_powertrain(&out));
}

/* ── Tests: tyres and session_id layouts ───────────────────────────────── */

/* A newer exporter may append a field to tyres: the known ones still land,
 * and the extra byte is ignored. */
void test_tyres_longer_payload_keeps_known_fields(void) {
	telemetry_tyres_t ty = {0};
	ty.tyre_pressure[0] = 27.5f;
	ty.tyre_temp[3] = 88.0f;
	ty.tyre_compound = 2;
	uint8_t payload[sizeof(telemetry_tyres_t) + 1];
	memcpy(payload, &ty, sizeof(ty));
	payload[sizeof(ty)] = 0xAB;

	TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_packet(TELEM_PKT_TYRES, payload, sizeof(payload)));

	telemetry_tyres_t out = {0};
	TEST_ASSERT_TRUE(telemetry_consumer_get_tyres(&out));
	TEST_ASSERT_EQUAL_MEMORY(&ty, &out, sizeof(ty));
	TEST_ASSERT_EQUAL_UINT32(1, telemetry_consumer_get_snapshot()->tyres_update_count);
}

/* An exporter from before a field is appended sends exactly the minimum. A full
 * packet goes first, so the bytes past the minimum must read as zero rather than
 * keep that packet's values. */
void test_tyres_minimum_payload_is_accepted(void) {
	telemetry_tyres_t full;
	memset(&full, 0x5A, sizeof(full));
	feed_packet(TELEM_PKT_TYRES, &full, sizeof(full));

	telemetry_tyres_t ty = {0};
	ty.tyre_pressure[3] = 26.5f;
	ty.tyre_temp[1] = 91.0f;
	ty.tyre_compound = 3;
	TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_packet(TELEM_PKT_TYRES, &ty, TELEM_TYRES_MIN_PAYLOAD));

	telemetry_tyres_t expected = {0};
	memcpy(&expected, &ty, TELEM_TYRES_MIN_PAYLOAD);
	telemetry_tyres_t out = {0};
	TEST_ASSERT_TRUE(telemetry_consumer_get_tyres(&out));
	TEST_ASSERT_EQUAL_MEMORY(&expected, &out, sizeof(out));
	TEST_ASSERT_EQUAL_UINT32(2, telemetry_consumer_get_snapshot()->tyres_update_count);
}

/* Below the minimum the packet is dropped: the snapshot keeps the last good
 * packet, its count does not move and no redraw is flagged. */
void test_tyres_shorter_than_minimum_is_dropped(void) {
	telemetry_tyres_t ty = {0};
	ty.tyre_temp[0] = 85.0f;
	ty.tyre_compound = 1;
	feed_packet(TELEM_PKT_TYRES, &ty, sizeof(ty));
	telemetry_consumer_take_dirty();

	telemetry_tyres_t other;
	memset(&other, 0x5A, sizeof(other));
	feed_packet(TELEM_PKT_TYRES, &other, TELEM_TYRES_MIN_PAYLOAD - 1);

	telemetry_tyres_t out = {0};
	TEST_ASSERT_TRUE(telemetry_consumer_get_tyres(&out));
	TEST_ASSERT_EQUAL_MEMORY(&ty, &out, sizeof(ty));
	TEST_ASSERT_EQUAL_UINT32(1, telemetry_consumer_get_snapshot()->tyres_update_count);
	TEST_ASSERT_FALSE(telemetry_consumer_take_dirty() & DIRTY_TYRES);
}

/* Same three cases for session_id, whose track and car name a skin shows. */
void test_session_id_longer_payload_keeps_known_fields(void) {
	telemetry_session_id_t sid = {
		.track_name = "monza",
		.car_model = "gt3_car",
		.session_type = 2,
	};
	uint8_t payload[sizeof(telemetry_session_id_t) + 1];
	memcpy(payload, &sid, sizeof(sid));
	payload[sizeof(sid)] = 0xAB;

	TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_packet(TELEM_PKT_SESSION_ID, payload, sizeof(payload)));

	telemetry_session_id_t out = {0};
	TEST_ASSERT_TRUE(telemetry_consumer_get_session_id(&out));
	TEST_ASSERT_EQUAL_MEMORY(&sid, &out, sizeof(sid));
	TEST_ASSERT_EQUAL_UINT32(1, telemetry_consumer_get_snapshot()->session_id_update_count);
}

void test_session_id_minimum_payload_is_accepted(void) {
	telemetry_session_id_t full;
	memset(&full, 0x5A, sizeof(full));
	feed_packet(TELEM_PKT_SESSION_ID, &full, sizeof(full));

	telemetry_session_id_t sid = {
		.track_name = "spa",
		.car_model = "gt4_car",
		.session_type = 3,
	};
	TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_packet(TELEM_PKT_SESSION_ID, &sid, TELEM_SESSION_ID_MIN_PAYLOAD));

	telemetry_session_id_t expected = {0};
	memcpy(&expected, &sid, TELEM_SESSION_ID_MIN_PAYLOAD);
	telemetry_session_id_t out = {0};
	TEST_ASSERT_TRUE(telemetry_consumer_get_session_id(&out));
	TEST_ASSERT_EQUAL_MEMORY(&expected, &out, sizeof(out));
	TEST_ASSERT_EQUAL_UINT32(2, telemetry_consumer_get_snapshot()->session_id_update_count);
}

void test_session_id_shorter_than_minimum_is_dropped(void) {
	telemetry_session_id_t sid = {
		.track_name = "monza",
		.car_model = "gt3_car",
		.session_type = 1,
	};
	feed_packet(TELEM_PKT_SESSION_ID, &sid, sizeof(sid));
	telemetry_consumer_take_dirty();

	telemetry_session_id_t other;
	memset(&other, 0x5A, sizeof(other));
	feed_packet(TELEM_PKT_SESSION_ID, &other, TELEM_SESSION_ID_MIN_PAYLOAD - 1);

	telemetry_session_id_t out = {0};
	TEST_ASSERT_TRUE(telemetry_consumer_get_session_id(&out));
	TEST_ASSERT_EQUAL_MEMORY(&sid, &out, sizeof(sid));
	TEST_ASSERT_EQUAL_UINT32(1, telemetry_consumer_get_snapshot()->session_id_update_count);
	TEST_ASSERT_FALSE(telemetry_consumer_take_dirty() & DIRTY_SESSION_INFO);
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

/* ── Tests: system command FIFO ────────────────────────────────────────── */

void test_command_queue_preserves_fifo_order(void) {
	const uint8_t arg_a = 2, arg_b = 1;
	feed_command(SYS_CMD_SET_SCREEN, 1, &arg_a, 1);
	feed_command(SYS_CMD_DEBUG_OVERLAY, 2, &arg_b, 1);
	feed_command_no_args(SYS_CMD_RELOAD_SKIN, 3);

	telemetry_command_t cmd = {0};

	TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
	TEST_ASSERT_EQUAL_UINT8(SYS_CMD_SET_SCREEN, cmd.command);
	TEST_ASSERT_EQUAL_UINT8(1, cmd.seq);
	TEST_ASSERT_EQUAL_UINT8(1, cmd.arg_len);
	TEST_ASSERT_EQUAL_UINT8(2, cmd.args[0]);

	TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
	TEST_ASSERT_EQUAL_UINT8(SYS_CMD_DEBUG_OVERLAY, cmd.command);
	TEST_ASSERT_EQUAL_UINT8(1, cmd.args[0]);

	TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
	TEST_ASSERT_EQUAL_UINT8(SYS_CMD_RELOAD_SKIN, cmd.command);
	TEST_ASSERT_EQUAL_UINT8(0, cmd.arg_len);

	TEST_ASSERT_FALSE(telemetry_consumer_take_command(&cmd));
}

/* The failure the FIFO exists to prevent: a snapshot slot would keep only
 * the second of two commands that arrive between two drains. */
void test_two_commands_in_one_poll_window_both_survive(void) {
	const uint8_t skin_arg = 0;
	feed_command(SYS_CMD_SET_SKIN, 10, &skin_arg, 1);
	feed_command(SYS_CMD_SET_SCREEN, 11, &skin_arg, 1);

	telemetry_command_t cmd = {0};
	TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
	TEST_ASSERT_EQUAL_UINT8(SYS_CMD_SET_SKIN, cmd.command);
	TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
	TEST_ASSERT_EQUAL_UINT8(SYS_CMD_SET_SCREEN, cmd.command);

	const telemetry_snapshot_t *snap = telemetry_consumer_get_snapshot();
	TEST_ASSERT_EQUAL_UINT32(2, snap->commands_queued);
}

void test_command_queue_overflow_drops_newest(void) {
	for (uint8_t i = 0; i < TELEM_CMD_QUEUE_DEPTH; i++) {
		feed_command_no_args(SYS_CMD_SET_SCREEN, i);
	}
	/* One past capacity — the newest is dropped, the queued ones survive. */
	feed_command_no_args(SYS_CMD_SET_SCREEN, TELEM_CMD_QUEUE_DEPTH);

	const telemetry_snapshot_t *snap = telemetry_consumer_get_snapshot();
	TEST_ASSERT_EQUAL_UINT32(TELEM_CMD_QUEUE_DEPTH, snap->commands_queued);
	TEST_ASSERT_EQUAL_UINT32(1, snap->commands_dropped);

	telemetry_command_t cmd = {0};
	for (uint8_t i = 0; i < TELEM_CMD_QUEUE_DEPTH; i++) {
		TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
		TEST_ASSERT_EQUAL_UINT8(i, cmd.seq);
	}
	TEST_ASSERT_FALSE(telemetry_consumer_take_command(&cmd));

	/* The parser must still be in sync after the drop. */
	telemetry_powertrain_t pt = {0};
	pt.rpm = 7200;
	TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_packet(TELEM_PKT_POWERTRAIN, &pt, sizeof(pt)));
	telemetry_powertrain_t out = {0};
	TEST_ASSERT_TRUE(telemetry_consumer_get_powertrain(&out));
	TEST_ASSERT_EQUAL_UINT16(7200, out.rpm);
}

/* No ACK path, so the host sends each frame 2-3 times. */
void test_command_repeat_executes_once(void) {
	const uint8_t delta = 1;
	for (int i = 0; i < 3; i++) {
		feed_command(SYS_CMD_CYCLE_SCREEN, 7, &delta, 1);
	}

	telemetry_command_t cmd = {0};
	TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
	TEST_ASSERT_EQUAL_UINT8(SYS_CMD_CYCLE_SCREEN, cmd.command);
	TEST_ASSERT_FALSE(telemetry_consumer_take_command(&cmd));

	const telemetry_snapshot_t *snap = telemetry_consumer_get_snapshot();
	TEST_ASSERT_EQUAL_UINT32(2, snap->commands_duplicate);
}

/* Interleaved repeats — the case a single-slot dedupe memory fails. */
void test_command_dedupe_survives_interleaved_repeats(void) {
	for (int i = 0; i < 2; i++) {
		feed_command_no_args(SYS_CMD_CYCLE_SCREEN, 1);
		feed_command_no_args(SYS_CMD_DEBUG_OVERLAY, 1);
	}

	telemetry_command_t cmd = {0};
	TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
	TEST_ASSERT_EQUAL_UINT8(SYS_CMD_CYCLE_SCREEN, cmd.command);
	TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
	TEST_ASSERT_EQUAL_UINT8(SYS_CMD_DEBUG_OVERLAY, cmd.command);
	TEST_ASSERT_FALSE(telemetry_consumer_take_command(&cmd));
}

/* A different SEQ is a different command, even for the same opcode. */
void test_command_same_opcode_new_seq_is_accepted(void) {
	feed_command_no_args(SYS_CMD_CYCLE_SCREEN, 1);
	feed_command_no_args(SYS_CMD_CYCLE_SCREEN, 2);

	telemetry_command_t cmd = {0};
	TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
	TEST_ASSERT_EQUAL_UINT8(1, cmd.seq);
	TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
	TEST_ASSERT_EQUAL_UINT8(2, cmd.seq);
}

/* A dropped command must not be remembered as accepted, or the retransmit
 * that exists to recover it would be discarded as a duplicate. */
void test_dropped_command_can_be_retried(void) {
	for (uint8_t i = 0; i < TELEM_CMD_QUEUE_DEPTH; i++) {
		feed_command_no_args(SYS_CMD_SET_SCREEN, i);
	}
	feed_command_no_args(SYS_CMD_REBOOT, 99); /* dropped: queue full */

	telemetry_command_t cmd = {0};
	while (telemetry_consumer_take_command(&cmd)) {
		/* drain */
	}

	feed_command_no_args(SYS_CMD_REBOOT, 99); /* host retransmit */
	TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
	TEST_ASSERT_EQUAL_UINT8(SYS_CMD_REBOOT, cmd.command);
	TEST_ASSERT_EQUAL_UINT8(99, cmd.seq);
}

/* Forward compatibility: an opcode this build does not know is counted, but
 * still delivered — a newer exporter must not be able to stall the queue. */
void test_unknown_opcode_is_counted_and_still_queued(void) {
	const uint8_t arg = 9;
	feed_command(0x42, 1, &arg, 1);

	telemetry_command_t cmd = {0};
	TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
	TEST_ASSERT_EQUAL_UINT8(0x42, cmd.command);
	TEST_ASSERT_EQUAL_UINT8(9, cmd.args[0]);

	const telemetry_snapshot_t *snap = telemetry_consumer_get_snapshot();
	TEST_ASSERT_EQUAL_UINT32(1, snap->commands_unknown);
	TEST_ASSERT_EQUAL_UINT32(1, snap->commands_queued);
	TEST_ASSERT_EQUAL_UINT32(0, snap->packets_errors);
}

void test_known_opcodes_are_not_counted_as_unknown(void) {
	const uint8_t arg = 0;
	feed_command(SYS_CMD_SET_SCREEN, 1, &arg, 1);
	feed_command(SYS_CMD_CYCLE_SCREEN, 2, &arg, 1);
	feed_command_no_args(SYS_CMD_RELOAD_SKIN, 3);
	feed_command_no_args(SYS_CMD_REBOOT, 4);

	const telemetry_snapshot_t *snap = telemetry_consumer_get_snapshot();
	TEST_ASSERT_EQUAL_UINT32(4, snap->commands_queued);
	TEST_ASSERT_EQUAL_UINT32(0, snap->commands_unknown);
}

/* #122: GET_INFO is a protocol 1.0 opcode, queued for dash_app like the others. */
void test_get_info_is_a_known_opcode(void) {
	feed_command_no_args(SYS_CMD_GET_INFO, 1);

	const telemetry_snapshot_t *snap = telemetry_consumer_get_snapshot();
	TEST_ASSERT_EQUAL_UINT32(1, snap->commands_queued);
	TEST_ASSERT_EQUAL_UINT32(0, snap->commands_unknown);
}

void test_get_cert_is_a_known_opcode(void) {
	feed_command_no_args(SYS_CMD_GET_CERT, 1);

	const telemetry_snapshot_t *snap = telemetry_consumer_get_snapshot();
	TEST_ASSERT_EQUAL_UINT32(1, snap->commands_queued);
	TEST_ASSERT_EQUAL_UINT32(0, snap->commands_unknown);
}

/* A retransmitted unknown command must count once, like any other repeat. */
void test_unknown_opcode_repeat_counts_once(void) {
	for (int i = 0; i < 3; i++) {
		feed_command_no_args(0x42, 5);
	}

	const telemetry_snapshot_t *snap = telemetry_consumer_get_snapshot();
	TEST_ASSERT_EQUAL_UINT32(1, snap->commands_unknown);
	TEST_ASSERT_EQUAL_UINT32(2, snap->commands_duplicate);
}

void test_command_short_payload_rejected(void) {
	uint8_t payload[1] = {SYS_CMD_SET_SCREEN}; /* LEN = 1: no SEQ byte */
	TEST_ASSERT_EQUAL(TELEM_ERR_BAD_PAYLOAD, feed_packet(TELEM_PKT_SYSTEM, payload, 1));

	telemetry_command_t cmd = {0};
	TEST_ASSERT_FALSE(telemetry_consumer_take_command(&cmd));

	const telemetry_snapshot_t *snap = telemetry_consumer_get_snapshot();
	TEST_ASSERT_EQUAL_UINT32(0, snap->commands_queued);
	TEST_ASSERT_EQUAL_UINT32(1, snap->packets_errors);
}

void test_command_args_are_truncated(void) {
	uint8_t args[TELEM_CMD_MAX_ARGS + 1];
	for (size_t i = 0; i < sizeof(args); i++) {
		args[i] = (uint8_t)i;
	}
	feed_command(SYS_CMD_SET_SKIN, 4, args, (uint8_t)sizeof(args));

	telemetry_command_t cmd = {0};
	TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
	TEST_ASSERT_EQUAL_UINT8(TELEM_CMD_MAX_ARGS, cmd.arg_len);
	TEST_ASSERT_EQUAL_UINT8_ARRAY(args, cmd.args, TELEM_CMD_MAX_ARGS);
}

void test_take_command_on_empty_queue_leaves_output_untouched(void) {
	telemetry_command_t cmd = {0};
	cmd.command = 0xEE;
	cmd.seq = 0xEE;
	TEST_ASSERT_FALSE(telemetry_consumer_take_command(&cmd));
	TEST_ASSERT_EQUAL_UINT8(0xEE, cmd.command);
	TEST_ASSERT_EQUAL_UINT8(0xEE, cmd.seq);
	TEST_ASSERT_FALSE(telemetry_consumer_take_command(NULL));
}

void test_init_clears_pending_commands(void) {
	feed_command_no_args(SYS_CMD_SET_SCREEN, 1);
	feed_command_no_args(SYS_CMD_SET_SCREEN, 2);

	telemetry_consumer_init();

	telemetry_command_t cmd = {0};
	TEST_ASSERT_FALSE(telemetry_consumer_take_command(&cmd));
}

/* ── Main ──────────────────────────────────────────────────────────────── */

int main(void) {
	UNITY_BEGIN();

	RUN_TEST(test_session_packet_dispatched);
	RUN_TEST(test_session_sets_new_timing_flag);
	RUN_TEST(test_electronics_packet_dispatched);
	RUN_TEST(test_electronics_sets_new_dashboard_flag);
	RUN_TEST(test_session_old_layout_is_accepted_and_zero_filled);
	RUN_TEST(test_session_old_layout_clears_a_previous_predicted_lap);
	RUN_TEST(test_session_shorter_than_old_layout_is_dropped);
	RUN_TEST(test_session_longer_payload_keeps_known_fields);
	RUN_TEST(test_electronics_old_layout_is_accepted_and_zero_filled);
	RUN_TEST(test_electronics_shorter_than_old_layout_is_dropped);
	RUN_TEST(test_powertrain_still_dispatched);
	RUN_TEST(test_powertrain_old_layout_is_accepted_and_fuel_used_is_none);
	RUN_TEST(test_powertrain_old_layout_clears_a_previous_fuel_used);
	RUN_TEST(test_powertrain_shorter_than_old_layout_is_dropped);
	RUN_TEST(test_tyres_longer_payload_keeps_known_fields);
	RUN_TEST(test_tyres_minimum_payload_is_accepted);
	RUN_TEST(test_tyres_shorter_than_minimum_is_dropped);
	RUN_TEST(test_session_id_longer_payload_keeps_known_fields);
	RUN_TEST(test_session_id_minimum_payload_is_accepted);
	RUN_TEST(test_session_id_shorter_than_minimum_is_dropped);
	RUN_TEST(test_unknown_type_returns_error);
	RUN_TEST(test_snapshot_update_counts);

	RUN_TEST(test_command_queue_preserves_fifo_order);
	RUN_TEST(test_two_commands_in_one_poll_window_both_survive);
	RUN_TEST(test_command_queue_overflow_drops_newest);
	RUN_TEST(test_command_repeat_executes_once);
	RUN_TEST(test_command_dedupe_survives_interleaved_repeats);
	RUN_TEST(test_command_same_opcode_new_seq_is_accepted);
	RUN_TEST(test_dropped_command_can_be_retried);
	RUN_TEST(test_unknown_opcode_is_counted_and_still_queued);
	RUN_TEST(test_known_opcodes_are_not_counted_as_unknown);
	RUN_TEST(test_get_info_is_a_known_opcode);
	RUN_TEST(test_get_cert_is_a_known_opcode);
	RUN_TEST(test_unknown_opcode_repeat_counts_once);
	RUN_TEST(test_command_short_payload_rejected);
	RUN_TEST(test_command_args_are_truncated);
	RUN_TEST(test_take_command_on_empty_queue_leaves_output_untouched);
	RUN_TEST(test_init_clears_pending_commands);

	return UNITY_END();
}
