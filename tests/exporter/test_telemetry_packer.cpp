/**
 * Host tests for the packet builders in telemetry_packer.cpp: system commands,
 * and the session and electronics telemetry packets.
 *
 * The exporter binary is Windows-only, but the packer is plain arithmetic over
 * a byte buffer, so it builds here. Feeding its output byte-by-byte into the
 * firmware's own telemetry_consumer is what makes these worth writing: they
 * prove the two halves of the protocol agree on the wire format. No
 * consumer-side test can check that -- those hand-roll their frames, so a
 * packer that disagreed with them would still pass.
 */

#include <string.h>
#include <unity.h>

#include <cmath>
#include <cstdint>

#include "telemetry_consumer.h"
#include "io/packer/telemetry_packer.h"

void setUp(void) { telemetry_consumer_init(); }
void tearDown(void) {}

/* ── Helpers ─────────────────────────────────────────────────────────────── */

/* Push a framed packet through the parser one byte at a time, exactly as the
 * UART task would. */
static telemetry_status_t feed_frame(const uint8_t* buf, size_t len) {
    telemetry_status_t status = TELEM_OK;
    for (size_t i = 0; i < len; i++) {
        status = telemetry_consumer_feed_byte(buf[i]);
    }
    return status;
}

/* ── Framing ─────────────────────────────────────────────────────────────── */

/* The regression guard for the one thing this builder can get badly wrong:
 * LEN must be header+args, not sizeof(telemetry_system_command_t). Packing the
 * whole struct would make the dash read arg_len as 40 and inflate a 7-byte
 * frame to 47 on a link already carrying 60 Hz telemetry. */
void test_set_screen_frame_is_minimal(void) {
    const uint8_t index = 2;
    uint8_t buf[TELEMETRY_MAX_FRAME_SIZE];
    size_t len = 0;

    TEST_ASSERT_TRUE(BuildSystemCommandPacket(SYS_CMD_SET_SCREEN, 7, &index, 1, buf, &len));

    /* START(2) + TYPE + LEN + CMD + SEQ + ARG + CRC */
    TEST_ASSERT_EQUAL_size_t(8, len);
    TEST_ASSERT_EQUAL_UINT8(TELEMETRY_START_BYTE_1, buf[0]);
    TEST_ASSERT_EQUAL_UINT8(TELEMETRY_START_BYTE_2, buf[1]);
    TEST_ASSERT_EQUAL_UINT8(TELEM_PKT_SYSTEM, buf[2]);
    TEST_ASSERT_EQUAL_UINT8(TELEM_CMD_HEADER_SIZE + 1, buf[3]);
    TEST_ASSERT_EQUAL_UINT8(SYS_CMD_SET_SCREEN, buf[4]);
    TEST_ASSERT_EQUAL_UINT8(7, buf[5]);
    TEST_ASSERT_EQUAL_UINT8(index, buf[6]);
}

void test_crc_covers_type_length_and_payload(void) {
    const uint8_t index = 3;
    uint8_t buf[TELEMETRY_MAX_FRAME_SIZE];
    size_t len = 0;

    TEST_ASSERT_TRUE(BuildSystemCommandPacket(SYS_CMD_SET_SCREEN, 1, &index, 1, buf, &len));
    TEST_ASSERT_EQUAL_UINT8(telemetry_crc8(&buf[2], len - 3), buf[len - 1]);
}

/* ── Round-trip through the real consumer ────────────────────────────────── */

void test_set_screen_round_trips(void) {
    const uint8_t index = 2;
    uint8_t buf[TELEMETRY_MAX_FRAME_SIZE];
    size_t len = 0;

    TEST_ASSERT_TRUE(BuildSystemCommandPacket(SYS_CMD_SET_SCREEN, 7, &index, 1, buf, &len));
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));

    telemetry_command_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
    TEST_ASSERT_EQUAL_UINT8(SYS_CMD_SET_SCREEN, cmd.command);
    TEST_ASSERT_EQUAL_UINT8(7, cmd.seq);
    TEST_ASSERT_EQUAL_UINT8(1, cmd.arg_len);
    TEST_ASSERT_EQUAL_UINT8(index, cmd.args[0]);
    TEST_ASSERT_FALSE(telemetry_consumer_take_command(&cmd));
}

void test_no_arg_command_round_trips(void) {
    uint8_t buf[TELEMETRY_MAX_FRAME_SIZE];
    size_t len = 0;

    TEST_ASSERT_TRUE(BuildSystemCommandPacket(SYS_CMD_REBOOT, 42, nullptr, 0, buf, &len));
    TEST_ASSERT_EQUAL_size_t(7, len);
    TEST_ASSERT_EQUAL_UINT8(TELEM_CMD_HEADER_SIZE, buf[3]);
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));

    telemetry_command_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
    TEST_ASSERT_EQUAL_UINT8(SYS_CMD_REBOOT, cmd.command);
    TEST_ASSERT_EQUAL_UINT8(42, cmd.seq);
    TEST_ASSERT_EQUAL_UINT8(0, cmd.arg_len);
}

/* CYCLE_SCREEN carries an i8 delta. It travels as a raw byte, so a negative
 * delta must survive the trip and come back as -1, not 255. */
void test_negative_cycle_delta_round_trips(void) {
    const int8_t delta = -1;
    uint8_t buf[TELEMETRY_MAX_FRAME_SIZE];
    size_t len = 0;

    TEST_ASSERT_TRUE(BuildSystemCommandPacket(SYS_CMD_CYCLE_SCREEN, 1, &delta, sizeof(delta), buf, &len));
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));

    telemetry_command_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
    TEST_ASSERT_EQUAL_UINT8(1, cmd.arg_len);
    TEST_ASSERT_EQUAL_INT8(-1, (int8_t)cmd.args[0]);
}

/* SET_SKIN accepts both a NUL-padded and an exact-length name (see
 * skin_catalog_name_from_args). The builder reads exactly arg_len bytes from
 * args, so a caller who wants the
 * spec's NUL-padded char[32] hands over a real 32-byte buffer -- and gets it
 * back byte-for-byte, trailing NULs included. */
void test_set_skin_fixed_width_name_round_trips(void) {
    char name[32];
    memset(name, 0, sizeof(name));
    memcpy(name, "dark", 4);

    uint8_t buf[TELEMETRY_MAX_FRAME_SIZE];
    size_t len = 0;

    TEST_ASSERT_TRUE(BuildSystemCommandPacket(SYS_CMD_SET_SKIN, 3, name, sizeof(name), buf, &len));
    TEST_ASSERT_EQUAL_size_t(TELEMETRY_HEADER_SIZE + TELEM_CMD_HEADER_SIZE + sizeof(name) + TELEMETRY_CRC_SIZE, len);
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));

    telemetry_command_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
    TEST_ASSERT_EQUAL_UINT8(sizeof(name), cmd.arg_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(name, cmd.args, sizeof(name));
}

/* The cheaper alternative the derived arg count buys: send only the name and
 * let LEN carry its width. Nothing pads it, so nothing has to be stripped. */
void test_set_skin_variable_width_name_round_trips(void) {
    const char name[] = "dark";
    const uint8_t name_len = (uint8_t)(sizeof(name) - 1);

    uint8_t buf[TELEMETRY_MAX_FRAME_SIZE];
    size_t len = 0;

    TEST_ASSERT_TRUE(BuildSystemCommandPacket(SYS_CMD_SET_SKIN, 3, name, name_len, buf, &len));
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));

    telemetry_command_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
    TEST_ASSERT_EQUAL_UINT8(name_len, cmd.arg_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(name, cmd.args, name_len);
}

/* The acceptance criterion the FIFO exists for, driven from the host side:
 * two frames built back-to-back both land, in order. */
void test_two_commands_in_one_window_both_land(void) {
    const uint8_t skin_idx = 0, screen_idx = 1;
    uint8_t buf[TELEMETRY_MAX_FRAME_SIZE];
    size_t len = 0;

    TEST_ASSERT_TRUE(BuildSystemCommandPacket(SYS_CMD_SET_SKIN, 10, &skin_idx, 1, buf, &len));
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));
    TEST_ASSERT_TRUE(BuildSystemCommandPacket(SYS_CMD_SET_SCREEN, 11, &screen_idx, 1, buf, &len));
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));

    telemetry_command_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
    TEST_ASSERT_EQUAL_UINT8(SYS_CMD_SET_SKIN, cmd.command);
    TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
    TEST_ASSERT_EQUAL_UINT8(SYS_CMD_SET_SCREEN, cmd.command);
    TEST_ASSERT_FALSE(telemetry_consumer_take_command(&cmd));
}

/* The repeat-and-dedupe contract: since there is no ACK, the host sends the
 * same command three times. Holding seq fixed is what makes the dash apply it
 * once -- CYCLE_SCREEN +1 must advance one screen, not three. */
void test_repeated_frame_executes_once(void) {
    const int8_t delta = 1;
    uint8_t buf[TELEMETRY_MAX_FRAME_SIZE];
    size_t len = 0;

    TEST_ASSERT_TRUE(BuildSystemCommandPacket(SYS_CMD_CYCLE_SCREEN, 5, &delta, sizeof(delta), buf, &len));
    for (int i = 0; i < 3; i++) {
        TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));
    }

    telemetry_command_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
    TEST_ASSERT_EQUAL_UINT8(SYS_CMD_CYCLE_SCREEN, cmd.command);
    TEST_ASSERT_FALSE(telemetry_consumer_take_command(&cmd));

    const telemetry_snapshot_t* snap = telemetry_consumer_get_snapshot();
    TEST_ASSERT_EQUAL_UINT32(1, snap->commands_queued);
    TEST_ASSERT_EQUAL_UINT32(2, snap->commands_duplicate);
}

/* Bumping seq is how the caller says "this is a new command, apply it again". */
void test_same_opcode_new_seq_is_a_new_command(void) {
    const int8_t delta = 1;
    uint8_t buf[TELEMETRY_MAX_FRAME_SIZE];
    size_t len = 0;

    TEST_ASSERT_TRUE(BuildSystemCommandPacket(SYS_CMD_CYCLE_SCREEN, 5, &delta, sizeof(delta), buf, &len));
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));
    TEST_ASSERT_TRUE(BuildSystemCommandPacket(SYS_CMD_CYCLE_SCREEN, 6, &delta, sizeof(delta), buf, &len));
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));

    telemetry_command_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
    TEST_ASSERT_EQUAL_UINT8(5, cmd.seq);
    TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
    TEST_ASSERT_EQUAL_UINT8(6, cmd.seq);
}

/* ── Rejection ───────────────────────────────────────────────────────────── */

/* The consumer truncates oversized args because it must stay in frame sync
 * (telemetry_consumer.c). The host has no such constraint, so a caller passing
 * too many args gets told rather than silently sending something else. */
void test_oversized_args_rejected(void) {
    uint8_t args[TELEM_CMD_MAX_ARGS + 1];
    memset(args, 0xAB, sizeof(args));

    uint8_t buf[TELEMETRY_MAX_FRAME_SIZE];
    size_t len = 0xDEAD;

    TEST_ASSERT_FALSE(BuildSystemCommandPacket(SYS_CMD_SET_SKIN, 1, args, sizeof(args), buf, &len));
    TEST_ASSERT_EQUAL_size_t(0xDEAD, len); /* untouched on failure */
}

void test_null_args_with_nonzero_len_rejected(void) {
    uint8_t buf[TELEMETRY_MAX_FRAME_SIZE];
    size_t len = 0;
    TEST_ASSERT_FALSE(BuildSystemCommandPacket(SYS_CMD_SET_SCREEN, 1, nullptr, 1, buf, &len));
}

/* A full-width payload still fits the existing framing: no MAX_PAYLOAD bump,
 * no exporter re-sync. */
void test_max_args_still_fits_the_frame(void) {
    uint8_t args[TELEM_CMD_MAX_ARGS];
    memset(args, 0x5A, sizeof(args));

    uint8_t buf[TELEMETRY_MAX_FRAME_SIZE];
    size_t len = 0;

    TEST_ASSERT_TRUE(BuildSystemCommandPacket(SYS_CMD_SET_SKIN, 1, args, sizeof(args), buf, &len));
    TEST_ASSERT_TRUE(len <= TELEMETRY_MAX_FRAME_SIZE);
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));

    telemetry_command_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
    TEST_ASSERT_EQUAL_UINT8(TELEM_CMD_MAX_ARGS, cmd.arg_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(args, cmd.args, TELEM_CMD_MAX_ARGS);
}

/* ── Coexistence with telemetry ──────────────────────────────────────────── */

/* A command frame between two telemetry frames must not disturb the snapshot
 * path, and the telemetry frames must not disturb the queue. */
void test_command_between_telemetry_frames_disturbs_neither(void) {
    NormalizedTelemetry t;
    memset(&t, 0, sizeof(t));
    t.rpm = 7200;
    t.gear = 4;

    const uint8_t index = 1;
    uint8_t buf[TELEMETRY_MAX_FRAME_SIZE];
    size_t len = 0;

    TEST_ASSERT_TRUE(BuildPowertrainPacket(t, buf, &len));
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));
    TEST_ASSERT_TRUE(BuildSystemCommandPacket(SYS_CMD_SET_SCREEN, 1, &index, 1, buf, &len));
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));
    TEST_ASSERT_TRUE(BuildPowertrainPacket(t, buf, &len));
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));

    const telemetry_snapshot_t* snap = telemetry_consumer_get_snapshot();
    TEST_ASSERT_EQUAL_UINT16(7200, snap->powertrain.rpm);
    TEST_ASSERT_EQUAL_INT8(4, snap->powertrain.gear);
    TEST_ASSERT_EQUAL_UINT32(0, snap->packets_errors);

    telemetry_command_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    TEST_ASSERT_TRUE(telemetry_consumer_take_command(&cmd));
    TEST_ASSERT_EQUAL_UINT8(SYS_CMD_SET_SCREEN, cmd.command);
    TEST_ASSERT_FALSE(telemetry_consumer_take_command(&cmd));
}

/* ── Telemetry packets ───────────────────────────────────────────────────── */

/* Every session field set to a distinct value, so a field read from the wrong
 * offset shows up as another field's number. */
void test_session_round_trips_every_field(void) {
    NormalizedTelemetry t;
    memset(&t, 0, sizeof(t));
    t.delta_time_ms = -432;
    t.current_lap_time_ms = 45678;
    t.best_lap_time_ms = 91234;
    t.last_lap_time_ms = 92345;
    t.predicted_lap_time_ms = 90802;
    t.current_sector_time_ms = 15432;
    t.last_sector_time_ms = 30500;
    t.current_lap = 7;
    t.total_laps = 30;
    t.position = 3;
    t.total_cars = 24;

    uint8_t buf[TELEMETRY_MAX_FRAME_SIZE];
    size_t len = 0;
    TEST_ASSERT_TRUE(BuildSessionPacket(t, buf, &len));
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));

    telemetry_session_t out;
    memset(&out, 0, sizeof(out));
    TEST_ASSERT_TRUE(telemetry_consumer_get_session(&out));
    TEST_ASSERT_EQUAL_INT16(-432, out.delta_time_ms);
    TEST_ASSERT_EQUAL_UINT32(45678, out.current_lap_time_ms);
    TEST_ASSERT_EQUAL_UINT32(91234, out.best_lap_time_ms);
    TEST_ASSERT_EQUAL_UINT32(92345, out.last_lap_time_ms);
    TEST_ASSERT_EQUAL_UINT32(90802, out.predicted_lap_time_ms);
    TEST_ASSERT_EQUAL_UINT32(15432, out.current_sector_time_ms);
    TEST_ASSERT_EQUAL_UINT32(30500, out.last_sector_time_ms);
    TEST_ASSERT_EQUAL_UINT16(7, out.current_lap);
    TEST_ASSERT_EQUAL_UINT16(30, out.total_laps);
    TEST_ASSERT_EQUAL_INT16(3, out.position);
    TEST_ASSERT_EQUAL_INT16(24, out.total_cars);
}

/* fuel_used next to the other fuel fields, each with a value of its own, so a
 * field read from the wrong offset shows up as another field's number. */
void test_powertrain_round_trips_fuel_used(void) {
    NormalizedTelemetry t;
    memset(&t, 0, sizeof(t));
    t.fuel_remaining = 42.5f;
    t.fuel_per_lap = 2.75f;
    t.laps_remaining_on_fuel = 15.5f;
    t.water_temp = 88.0f;
    t.oil_temp = 104.0f;
    t.fuel_used = 17.25f;

    uint8_t buf[TELEMETRY_MAX_FRAME_SIZE];
    size_t len = 0;
    TEST_ASSERT_TRUE(BuildPowertrainPacket(t, buf, &len));
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));

    telemetry_powertrain_t out;
    memset(&out, 0, sizeof(out));
    TEST_ASSERT_TRUE(telemetry_consumer_get_powertrain(&out));
    TEST_ASSERT_EQUAL_FLOAT(42.5f, out.fuel_remaining);
    TEST_ASSERT_EQUAL_FLOAT(2.75f, out.fuel_per_lap);
    TEST_ASSERT_EQUAL_FLOAT(15.5f, out.laps_remaining_on_fuel);
    TEST_ASSERT_EQUAL_FLOAT(88.0f, out.water_temp);
    TEST_ASSERT_EQUAL_FLOAT(104.0f, out.oil_temp);
    TEST_ASSERT_EQUAL_FLOAT(17.25f, out.fuel_used);

    /* A stint not started yet is 0 used, a reading: it must not turn into no value. */
    t.fuel_used = 0.0f;
    TEST_ASSERT_TRUE(BuildPowertrainPacket(t, buf, &len));
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));
    TEST_ASSERT_TRUE(telemetry_consumer_get_powertrain(&out));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, out.fuel_used);

    /* No value goes out as TELEM_FLOAT_NONE and arrives as it. */
    t.fuel_used = TELEM_FLOAT_NONE;
    TEST_ASSERT_TRUE(BuildPowertrainPacket(t, buf, &len));
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));
    TEST_ASSERT_TRUE(telemetry_consumer_get_powertrain(&out));
    TEST_ASSERT_TRUE(std::isnan(out.fuel_used));
    TEST_ASSERT_EQUAL_FLOAT(42.5f, out.fuel_remaining);
}

void test_electronics_round_trips_levels_and_flags(void) {
    NormalizedTelemetry t;
    memset(&t, 0, sizeof(t));
    t.abs_level = 5;
    t.tc_level = 3;
    t.tc_cut = 7;
    t.engine_map = 2;
    t.pit_limiter = true;
    t.headlights_on = true;
    t.flashing_headlights = true;
    t.brake_temp[0] = 350.5f;
    t.brake_temp[3] = 412.5f;

    uint8_t buf[TELEMETRY_MAX_FRAME_SIZE];
    size_t len = 0;
    TEST_ASSERT_TRUE(BuildElectronicsPacket(t, buf, &len));
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));

    telemetry_electronics_t out;
    memset(&out, 0, sizeof(out));
    TEST_ASSERT_TRUE(telemetry_consumer_get_electronics(&out));
    TEST_ASSERT_EQUAL_UINT8(5, out.abs_level);
    TEST_ASSERT_EQUAL_UINT8(3, out.tc_level);
    TEST_ASSERT_EQUAL_UINT8(7, out.tc_cut);
    TEST_ASSERT_EQUAL_UINT8(2, out.engine_map);
    TEST_ASSERT_EQUAL_UINT8(TELEM_FLAG_PIT_LIMITER | TELEM_FLAG_HEADLIGHTS | TELEM_FLAG_FLASH_HEADLIGHTS, out.flags);
    TEST_ASSERT_EQUAL_FLOAT(350.5f, out.brake_temp[0]);
    TEST_ASSERT_EQUAL_FLOAT(412.5f, out.brake_temp[3]);
}

/* A flash with the headlights off is its own bit: an indicator on
 * TELEM_FLAG_HEADLIGHTS must not light with it. */
void test_flashing_headlights_sets_only_its_bit(void) {
    NormalizedTelemetry t;
    memset(&t, 0, sizeof(t));
    t.flashing_headlights = true;

    uint8_t buf[TELEMETRY_MAX_FRAME_SIZE];
    size_t len = 0;
    TEST_ASSERT_TRUE(BuildElectronicsPacket(t, buf, &len));
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));

    telemetry_electronics_t out;
    memset(&out, 0, sizeof(out));
    TEST_ASSERT_TRUE(telemetry_consumer_get_electronics(&out));
    TEST_ASSERT_EQUAL_UINT8(TELEM_FLAG_FLASH_HEADLIGHTS, out.flags);
}

/* What a provider may send for a value its game does not have. The dash must
 * show 0, the wire's "unavailable", never a wrapped -1 (71582:47.295, or a TC
 * cut of 255). */
void test_unavailable_values_reach_the_dash_as_zero(void) {
    NormalizedTelemetry t;
    memset(&t, 0, sizeof(t));
    t.predicted_lap_time_ms = -1;
    t.tc_cut = -1;

    uint8_t buf[TELEMETRY_MAX_FRAME_SIZE];
    size_t len = 0;
    TEST_ASSERT_TRUE(BuildSessionPacket(t, buf, &len));
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));
    TEST_ASSERT_TRUE(BuildElectronicsPacket(t, buf, &len));
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));

    telemetry_session_t ses;
    memset(&ses, 0xFF, sizeof(ses));
    TEST_ASSERT_TRUE(telemetry_consumer_get_session(&ses));
    TEST_ASSERT_EQUAL_UINT32(0, ses.predicted_lap_time_ms);

    telemetry_electronics_t el;
    memset(&el, 0xFF, sizeof(el));
    TEST_ASSERT_TRUE(telemetry_consumer_get_electronics(&el));
    TEST_ASSERT_EQUAL_UINT8(0, el.tc_cut);
}

void test_tc_cut_above_a_byte_is_clamped(void) {
    NormalizedTelemetry t;
    memset(&t, 0, sizeof(t));
    t.tc_cut = 300;

    TEST_ASSERT_EQUAL_UINT8(255, CurateElectronics(t).tc_cut);
}

/* ── "No value" ──────────────────────────────────────────────────────────── */

/* What a provider may hand over for a time its game does not have: a negative
 * placeholder, 0, or one far longer than any lap. Every one of the six times
 * must leave as TELEM_TIME_NONE, never as a wrapped or day-long time. */
void test_times_without_a_value_go_out_as_time_none(void) {
    const int no_value[] = {-1, 0, INT32_MAX, static_cast<int>(TELEM_TIME_MAX_MS) + 1};
    for (int v : no_value) {
        NormalizedTelemetry t;
        memset(&t, 0, sizeof(t));
        t.current_lap_time_ms = v;
        t.best_lap_time_ms = v;
        t.last_lap_time_ms = v;
        t.predicted_lap_time_ms = v;
        t.current_sector_time_ms = v;
        t.last_sector_time_ms = v;

        const telemetry_session_t ses = CurateSession(t);
        TEST_ASSERT_EQUAL_UINT32(TELEM_TIME_NONE, ses.current_lap_time_ms);
        TEST_ASSERT_EQUAL_UINT32(TELEM_TIME_NONE, ses.best_lap_time_ms);
        TEST_ASSERT_EQUAL_UINT32(TELEM_TIME_NONE, ses.last_lap_time_ms);
        TEST_ASSERT_EQUAL_UINT32(TELEM_TIME_NONE, ses.predicted_lap_time_ms);
        TEST_ASSERT_EQUAL_UINT32(TELEM_TIME_NONE, ses.current_sector_time_ms);
        TEST_ASSERT_EQUAL_UINT32(TELEM_TIME_NONE, ses.last_sector_time_ms);
    }
}

/* The bound is inclusive: 24 h is still a time (an endurance race's clock). */
void test_a_time_up_to_a_day_goes_out_unchanged(void) {
    NormalizedTelemetry t;
    memset(&t, 0, sizeof(t));
    t.current_lap_time_ms = 1;
    t.best_lap_time_ms = static_cast<int>(TELEM_TIME_MAX_MS);
    t.last_lap_time_ms = 92345;

    const telemetry_session_t ses = CurateSession(t);
    TEST_ASSERT_EQUAL_UINT32(1, ses.current_lap_time_ms);
    TEST_ASSERT_EQUAL_UINT32(TELEM_TIME_MAX_MS, ses.best_lap_time_ms);
    TEST_ASSERT_EQUAL_UINT32(92345, ses.last_lap_time_ms);
}

void test_total_laps_without_a_value_goes_out_as_count_none(void) {
    NormalizedTelemetry t;
    memset(&t, 0, sizeof(t));

    t.total_laps = -1;
    TEST_ASSERT_EQUAL_UINT16(TELEM_COUNT_NONE, CurateSession(t).total_laps);
    t.total_laps = 0;
    TEST_ASSERT_EQUAL_UINT16(TELEM_COUNT_NONE, CurateSession(t).total_laps);
    t.total_laps = 30;
    TEST_ASSERT_EQUAL_UINT16(30, CurateSession(t).total_laps);
    t.total_laps = 70000;  // would wrap to 4464
    TEST_ASSERT_EQUAL_UINT16(65535, CurateSession(t).total_laps);
}

/* A session type or compound outside its enum, from a provider that forgot to
 * map its game's own values, is no value rather than a number no skin knows. */
void test_enums_outside_their_range_go_out_as_enum_none(void) {
    NormalizedTelemetry t;
    memset(&t, 0, sizeof(t));

    t.session_type = static_cast<session_type_t>(6);
    TEST_ASSERT_EQUAL_UINT8(TELEM_ENUM_NONE, CurateSessionId(t).session_type);
    t.session_type = SESSION_UNKNOWN;
    TEST_ASSERT_EQUAL_UINT8(TELEM_ENUM_NONE, CurateSessionId(t).session_type);
    t.session_type = SESSION_HOTLAP;
    TEST_ASSERT_EQUAL_UINT8(SESSION_HOTLAP, CurateSessionId(t).session_type);

    t.tyre_compound = static_cast<tyre_compound_t>(7);
    TEST_ASSERT_EQUAL_UINT8(TELEM_ENUM_NONE, CurateTyres(t).tyre_compound);
    t.tyre_compound = TYRE_UNKNOWN;
    TEST_ASSERT_EQUAL_UINT8(TELEM_ENUM_NONE, CurateTyres(t).tyre_compound);
    t.tyre_compound = TYRE_WET;
    TEST_ASSERT_EQUAL_UINT8(TYRE_WET, CurateTyres(t).tyre_compound);
}

/* TELEM_FLOAT_NONE is NaN, and it has to survive the trip to the dash's
 * snapshot: nothing on the way may clamp or zero it. */
void test_float_none_reaches_the_dash(void) {
    NormalizedTelemetry t;
    memset(&t, 0, sizeof(t));
    t.oil_temp = TELEM_FLOAT_NONE;
    t.water_temp = 88.5f;
    for (int i = 0; i < 4; i++) {
        t.brake_temp[i] = TELEM_FLOAT_NONE;
    }

    uint8_t buf[TELEMETRY_MAX_FRAME_SIZE];
    size_t len = 0;
    TEST_ASSERT_TRUE(BuildPowertrainPacket(t, buf, &len));
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));
    TEST_ASSERT_TRUE(BuildElectronicsPacket(t, buf, &len));
    TEST_ASSERT_EQUAL(TELEM_PACKET_READY, feed_frame(buf, len));

    telemetry_powertrain_t pt;
    memset(&pt, 0, sizeof(pt));
    TEST_ASSERT_TRUE(telemetry_consumer_get_powertrain(&pt));
    TEST_ASSERT_TRUE(std::isnan(pt.oil_temp));
    TEST_ASSERT_EQUAL_FLOAT(88.5f, pt.water_temp);

    telemetry_electronics_t el;
    memset(&el, 0, sizeof(el));
    TEST_ASSERT_TRUE(telemetry_consumer_get_electronics(&el));
    for (int i = 0; i < 4; i++) {
        TEST_ASSERT_TRUE(std::isnan(el.brake_temp[i]));
    }
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_set_screen_frame_is_minimal);
    RUN_TEST(test_crc_covers_type_length_and_payload);
    RUN_TEST(test_set_screen_round_trips);
    RUN_TEST(test_no_arg_command_round_trips);
    RUN_TEST(test_negative_cycle_delta_round_trips);
    RUN_TEST(test_set_skin_fixed_width_name_round_trips);
    RUN_TEST(test_set_skin_variable_width_name_round_trips);
    RUN_TEST(test_two_commands_in_one_window_both_land);
    RUN_TEST(test_repeated_frame_executes_once);
    RUN_TEST(test_same_opcode_new_seq_is_a_new_command);
    RUN_TEST(test_oversized_args_rejected);
    RUN_TEST(test_null_args_with_nonzero_len_rejected);
    RUN_TEST(test_max_args_still_fits_the_frame);
    RUN_TEST(test_command_between_telemetry_frames_disturbs_neither);
    RUN_TEST(test_session_round_trips_every_field);
    RUN_TEST(test_powertrain_round_trips_fuel_used);
    RUN_TEST(test_electronics_round_trips_levels_and_flags);
    RUN_TEST(test_flashing_headlights_sets_only_its_bit);
    RUN_TEST(test_unavailable_values_reach_the_dash_as_zero);
    RUN_TEST(test_tc_cut_above_a_byte_is_clamped);
    RUN_TEST(test_times_without_a_value_go_out_as_time_none);
    RUN_TEST(test_a_time_up_to_a_day_goes_out_unchanged);
    RUN_TEST(test_total_laps_without_a_value_goes_out_as_count_none);
    RUN_TEST(test_enums_outside_their_range_go_out_as_enum_none);
    RUN_TEST(test_float_none_reaches_the_dash);
    return UNITY_END();
}
