/**
 * @file test_render_formatters.c
 * @brief Unit tests for render_formatters: binding lookup table and formatters.
 */

#include "render_formatters.h"
#include "telemetry_protocol.h"
#include "unity.h"
#include <stddef.h>
#include <string.h>

void setUp(void) {}
void tearDown(void) {}

/* ── Binding lookup: powertrain fields ──────────────────────────────────── */

void test_lookup_powertrain_rpm(void) {
	const render_binding_entry_t *e = render_binding_lookup("powertrain.rpm");
	TEST_ASSERT_NOT_NULL(e);
	TEST_ASSERT_EQUAL(TELEM_PKT_POWERTRAIN, e->packet_type);
	TEST_ASSERT_EQUAL(offsetof(telemetry_powertrain_t, rpm), e->field_offset);
	TEST_ASSERT_EQUAL_PTR(fmt_uint16, e->formatter);
}

void test_lookup_powertrain_gear(void) {
	const render_binding_entry_t *e = render_binding_lookup("powertrain.gear");
	TEST_ASSERT_NOT_NULL(e);
	TEST_ASSERT_EQUAL(TELEM_PKT_POWERTRAIN, e->packet_type);
	TEST_ASSERT_EQUAL_PTR(fmt_gear, e->formatter);
}

void test_lookup_powertrain_speed(void) {
	const render_binding_entry_t *e = render_binding_lookup("powertrain.speed_kph");
	TEST_ASSERT_NOT_NULL(e);
	TEST_ASSERT_EQUAL(TELEM_PKT_POWERTRAIN, e->packet_type);
	TEST_ASSERT_EQUAL_PTR(fmt_float0, e->formatter);
}

void test_lookup_powertrain_throttle(void) {
	const render_binding_entry_t *e = render_binding_lookup("powertrain.throttle_pct");
	TEST_ASSERT_NOT_NULL(e);
	TEST_ASSERT_EQUAL(TELEM_PKT_POWERTRAIN, e->packet_type);
	TEST_ASSERT_EQUAL_PTR(fmt_uint8, e->formatter);
	TEST_ASSERT_EQUAL(offsetof(telemetry_powertrain_t, throttle_pct), e->field_offset);
}

/* ── Binding lookup: session fields ────────────────────────────────────── */

void test_lookup_session_current_lap_time(void) {
	const render_binding_entry_t *e = render_binding_lookup("session.current_lap_time");
	TEST_ASSERT_NOT_NULL(e);
	TEST_ASSERT_EQUAL(TELEM_PKT_SESSION, e->packet_type);
	TEST_ASSERT_EQUAL_PTR(fmt_time, e->formatter);
	TEST_ASSERT_EQUAL(offsetof(telemetry_session_t, current_lap_time_ms), e->field_offset);
}

void test_lookup_session_position(void) {
	const render_binding_entry_t *e = render_binding_lookup("session.position");
	TEST_ASSERT_NOT_NULL(e);
	TEST_ASSERT_EQUAL(TELEM_PKT_SESSION, e->packet_type);
	TEST_ASSERT_EQUAL_PTR(fmt_uint16, e->formatter);
}

void test_lookup_session_predicted_lap_time(void) {
	const render_binding_entry_t *e = render_binding_lookup("session.predicted_lap_time");
	TEST_ASSERT_NOT_NULL(e);
	TEST_ASSERT_EQUAL(TELEM_PKT_SESSION, e->packet_type);
	TEST_ASSERT_EQUAL_PTR(fmt_time, e->formatter);
	TEST_ASSERT_EQUAL(offsetof(telemetry_session_t, predicted_lap_time_ms), e->field_offset);
}

/* ── Binding lookup: electronics fields ────────────────────────────────── */

void test_lookup_electronics_flags(void) {
	const render_binding_entry_t *e = render_binding_lookup("electronics.flags");
	TEST_ASSERT_NOT_NULL(e);
	TEST_ASSERT_EQUAL(TELEM_PKT_ELECTRONICS, e->packet_type);
	TEST_ASSERT_EQUAL_PTR(fmt_uint8, e->formatter);
	TEST_ASSERT_EQUAL(offsetof(telemetry_electronics_t, flags), e->field_offset);
}

void test_lookup_electronics_tc_level(void) {
	const render_binding_entry_t *e = render_binding_lookup("electronics.tc_level");
	TEST_ASSERT_NOT_NULL(e);
	TEST_ASSERT_EQUAL(TELEM_PKT_ELECTRONICS, e->packet_type);
	TEST_ASSERT_EQUAL_PTR(fmt_uint8, e->formatter);
}

void test_lookup_electronics_tc_cut(void) {
	const render_binding_entry_t *e = render_binding_lookup("electronics.tc_cut");
	TEST_ASSERT_NOT_NULL(e);
	TEST_ASSERT_EQUAL(TELEM_PKT_ELECTRONICS, e->packet_type);
	TEST_ASSERT_EQUAL_PTR(fmt_uint8, e->formatter);
	TEST_ASSERT_EQUAL(offsetof(telemetry_electronics_t, tc_cut), e->field_offset);
}

/* ── Binding lookup: not found / edge cases ────────────────────────────── */

void test_lookup_unknown_key_returns_null(void) { TEST_ASSERT_NULL(render_binding_lookup("nonexistent.field")); }

void test_lookup_null_key_returns_null(void) { TEST_ASSERT_NULL(render_binding_lookup(NULL)); }

void test_lookup_empty_key_returns_null(void) { TEST_ASSERT_NULL(render_binding_lookup("")); }

/* ── Formatter output verification ─────────────────────────────────────── */

void test_fmt_uint16_powertrain_rpm(void) {
	telemetry_powertrain_t pt = {0};
	pt.rpm = 7500;
	char buf[16];
	bool ok = fmt_uint16(&pt, (const void *)(size_t)offsetof(telemetry_powertrain_t, rpm), buf, sizeof(buf));
	TEST_ASSERT_TRUE(ok);
	TEST_ASSERT_EQUAL_STRING("7500", buf);
}

void test_fmt_gear_reverse(void) {
	telemetry_powertrain_t pt = {0};
	pt.gear = -1;
	char buf[16];
	bool ok = fmt_gear(&pt, NULL, buf, sizeof(buf));
	TEST_ASSERT_TRUE(ok);
	TEST_ASSERT_EQUAL_STRING("R", buf);
}

void test_fmt_gear_neutral(void) {
	telemetry_powertrain_t pt = {0};
	pt.gear = 0;
	char buf[16];
	bool ok = fmt_gear(&pt, NULL, buf, sizeof(buf));
	TEST_ASSERT_TRUE(ok);
	TEST_ASSERT_EQUAL_STRING("N", buf);
}

void test_fmt_gear_forward(void) {
	telemetry_powertrain_t pt = {0};
	pt.gear = 3;
	char buf[16];
	bool ok = fmt_gear(&pt, NULL, buf, sizeof(buf));
	TEST_ASSERT_TRUE(ok);
	TEST_ASSERT_EQUAL_STRING("3", buf);
}

void test_fmt_uint32_lap_time(void) {
	telemetry_session_t ses = {0};
	ses.current_lap_time_ms = 91234;
	char buf[16];
	bool ok =
		fmt_uint32(&ses, (const void *)(size_t)offsetof(telemetry_session_t, current_lap_time_ms), buf, sizeof(buf));
	TEST_ASSERT_TRUE(ok);
	TEST_ASSERT_EQUAL_STRING("91234", buf);
}

void test_fmt_float1_water_temp(void) {
	telemetry_powertrain_t pt = {0};
	pt.water_temp = 87.3f;
	char buf[16];
	bool ok = fmt_float1(&pt, (const void *)(size_t)offsetof(telemetry_powertrain_t, water_temp), buf, sizeof(buf));
	TEST_ASSERT_TRUE(ok);
	TEST_ASSERT_EQUAL_STRING("87.3", buf);
}

/* ── Main ──────────────────────────────────────────────────────────────── */

int main(void) {
	UNITY_BEGIN();

	/* Binding lookup — powertrain */
	RUN_TEST(test_lookup_powertrain_rpm);
	RUN_TEST(test_lookup_powertrain_gear);
	RUN_TEST(test_lookup_powertrain_speed);
	RUN_TEST(test_lookup_powertrain_throttle);

	/* Binding lookup — session */
	RUN_TEST(test_lookup_session_current_lap_time);
	RUN_TEST(test_lookup_session_position);
	RUN_TEST(test_lookup_session_predicted_lap_time);

	/* Binding lookup — electronics */
	RUN_TEST(test_lookup_electronics_flags);
	RUN_TEST(test_lookup_electronics_tc_level);
	RUN_TEST(test_lookup_electronics_tc_cut);

	/* Binding lookup — edge cases */
	RUN_TEST(test_lookup_unknown_key_returns_null);
	RUN_TEST(test_lookup_null_key_returns_null);
	RUN_TEST(test_lookup_empty_key_returns_null);

	/* Formatter output */
	RUN_TEST(test_fmt_uint16_powertrain_rpm);
	RUN_TEST(test_fmt_gear_reverse);
	RUN_TEST(test_fmt_gear_neutral);
	RUN_TEST(test_fmt_gear_forward);
	RUN_TEST(test_fmt_uint32_lap_time);
	RUN_TEST(test_fmt_float1_water_temp);

	return UNITY_END();
}
