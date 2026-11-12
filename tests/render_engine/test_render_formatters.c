/**
 * @file test_render_formatters.c
 * @brief Unit tests for render_formatters: binding lookup table and formatters.
 */

#include "render_formatters.h"
#include "telemetry_protocol.h"
#include "unity.h"
#include <math.h>
#include <stddef.h>
#include <string.h>

void setUp(void) {}
void tearDown(void) {}

/* The text a skin binding shows for one packet, formatted exactly as
 * render_engine_bind() would: the entry's formatter, its offset as ctx, and the
 * engine's own cache size, so a placeholder that does not fit fails here. */
static const char *render_key(const char *key, const void *pkt) {
	static char buf[RENDER_MAX_TEXT_LEN];
	const render_binding_entry_t *e = render_binding_lookup(key);
	TEST_ASSERT_NOT_NULL_MESSAGE(e, key);
	memset(buf, 0, sizeof(buf));
	TEST_ASSERT_TRUE(e->formatter(pkt, (const void *)e->field_offset, buf, sizeof(buf)));
	return buf;
}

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

/* fuel_used is shown like the fuel level it is measured in. */
void test_lookup_powertrain_fuel_used(void) {
	const render_binding_entry_t *e = render_binding_lookup("powertrain.fuel_used");
	TEST_ASSERT_NOT_NULL(e);
	TEST_ASSERT_EQUAL(TELEM_PKT_POWERTRAIN, e->packet_type);
	TEST_ASSERT_EQUAL(offsetof(telemetry_powertrain_t, fuel_used), e->field_offset);
	TEST_ASSERT_EQUAL_PTR(render_binding_lookup("powertrain.fuel_remaining")->formatter, e->formatter);
}

void test_fuel_used_text(void) {
	telemetry_powertrain_t pt;
	memset(&pt, 0, sizeof(pt));
	pt.fuel_remaining = 61.0f;
	pt.fuel_used = 12.34f;
	TEST_ASSERT_EQUAL_STRING("12.3", render_key("powertrain.fuel_used", &pt));
	pt.fuel_used = 0.0f;
	TEST_ASSERT_EQUAL_STRING("0.0", render_key("powertrain.fuel_used", &pt));
	pt.fuel_used = TELEM_FLOAT_NONE;
	TEST_ASSERT_EQUAL_STRING("--", render_key("powertrain.fuel_used", &pt));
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

/* ── Binding lookup: brake temperatures ────────────────────────────────── */

void test_lookup_electronics_brake_temps(void) {
	static const char *const keys[4] = {"electronics.brake_temp_fl", "electronics.brake_temp_fr",
										"electronics.brake_temp_rl", "electronics.brake_temp_rr"};
	for (size_t i = 0; i < 4; i++) {
		const render_binding_entry_t *e = render_binding_lookup(keys[i]);
		TEST_ASSERT_NOT_NULL_MESSAGE(e, keys[i]);
		TEST_ASSERT_EQUAL(TELEM_PKT_ELECTRONICS, e->packet_type);
		TEST_ASSERT_EQUAL_PTR(fmt_float1, e->formatter);
		TEST_ASSERT_EQUAL(offsetof(telemetry_electronics_t, brake_temp) + i * sizeof(float), e->field_offset);
	}
}

void test_brake_temps_render_their_own_corner(void) {
	telemetry_electronics_t el;
	memset(&el, 0, sizeof(el));
	el.brake_temp[0] = 410.0f;
	el.brake_temp[1] = 420.5f;
	el.brake_temp[2] = 330.0f;
	el.brake_temp[3] = TELEM_FLOAT_NONE;
	TEST_ASSERT_EQUAL_STRING("410.0", render_key("electronics.brake_temp_fl", &el));
	TEST_ASSERT_EQUAL_STRING("420.5", render_key("electronics.brake_temp_fr", &el));
	TEST_ASSERT_EQUAL_STRING("330.0", render_key("electronics.brake_temp_rl", &el));
	TEST_ASSERT_EQUAL_STRING("--", render_key("electronics.brake_temp_rr", &el));
}

/* ── "No value" placeholders, each next to a real value ────────────────── */

void test_time_none_shows_dashes(void) {
	telemetry_session_t ses;
	memset(&ses, 0, sizeof(ses));
	ses.last_lap_time_ms = TELEM_TIME_NONE;
	TEST_ASSERT_EQUAL_STRING("-:--.---", render_key("session.last_lap_time", &ses));
	ses.last_lap_time_ms = 91234;
	TEST_ASSERT_EQUAL_STRING("1:31.234", render_key("session.last_lap_time", &ses));
}

/* Recordings and exporters from before the sentinels sent ACC's "no lap yet"
 * as a time far longer than any lap. 24 h itself is still a time. */
void test_time_over_a_day_shows_dashes(void) {
	telemetry_session_t ses;
	memset(&ses, 0, sizeof(ses));
	ses.best_lap_time_ms = 2147483647u;
	TEST_ASSERT_EQUAL_STRING("-:--.---", render_key("session.best_lap_time", &ses));
	ses.best_lap_time_ms = TELEM_TIME_MAX_MS + 1u;
	TEST_ASSERT_EQUAL_STRING("-:--.---", render_key("session.best_lap_time", &ses));
	ses.best_lap_time_ms = TELEM_TIME_MAX_MS;
	TEST_ASSERT_EQUAL_STRING("1440:00.000", render_key("session.best_lap_time", &ses));
}

void test_every_time_binding_has_the_placeholder(void) {
	static const char *const keys[] = {
		"session.current_lap_time", "session.best_lap_time", "session.last_lap_time",
		"session.predicted_lap_time", "session.current_sector_time", "session.last_sector_time",
	};
	telemetry_session_t ses;
	memset(&ses, 0, sizeof(ses));
	for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
		TEST_ASSERT_EQUAL_STRING_MESSAGE("-:--.---", render_key(keys[i], &ses), keys[i]);
	}
}

void test_float_none_shows_dashes_in_every_precision(void) {
	telemetry_powertrain_t pt;
	memset(&pt, 0, sizeof(pt));
	const void *speed = (const void *)(size_t)offsetof(telemetry_powertrain_t, speed);
	char buf[RENDER_MAX_TEXT_LEN];

	pt.speed = TELEM_FLOAT_NONE;
	TEST_ASSERT_TRUE(fmt_float0(&pt, speed, buf, sizeof(buf)));
	TEST_ASSERT_EQUAL_STRING("--", buf);
	TEST_ASSERT_TRUE(fmt_float1(&pt, speed, buf, sizeof(buf)));
	TEST_ASSERT_EQUAL_STRING("--", buf);
	TEST_ASSERT_TRUE(fmt_float2(&pt, speed, buf, sizeof(buf)));
	TEST_ASSERT_EQUAL_STRING("--", buf);

	pt.speed = 87.3f;
	TEST_ASSERT_TRUE(fmt_float0(&pt, speed, buf, sizeof(buf)));
	TEST_ASSERT_EQUAL_STRING("87", buf);
	TEST_ASSERT_TRUE(fmt_float1(&pt, speed, buf, sizeof(buf)));
	TEST_ASSERT_EQUAL_STRING("87.3", buf);
	TEST_ASSERT_TRUE(fmt_float2(&pt, speed, buf, sizeof(buf)));
	TEST_ASSERT_EQUAL_STRING("87.30", buf);
}

/* Not a sentinel, but no more a reading than NaN: "inf" would be the only
 * other non-number a float binding could print. */
void test_infinite_float_shows_dashes(void) {
	telemetry_powertrain_t pt;
	memset(&pt, 0, sizeof(pt));
	const void *oil = (const void *)(size_t)offsetof(telemetry_powertrain_t, oil_temp);
	char buf[RENDER_MAX_TEXT_LEN];

	pt.oil_temp = INFINITY;
	TEST_ASSERT_TRUE(fmt_float0(&pt, oil, buf, sizeof(buf)));
	TEST_ASSERT_EQUAL_STRING("--", buf);
	pt.oil_temp = -INFINITY;
	TEST_ASSERT_TRUE(fmt_float1(&pt, oil, buf, sizeof(buf)));
	TEST_ASSERT_EQUAL_STRING("--", buf);
	TEST_ASSERT_TRUE(fmt_float2(&pt, oil, buf, sizeof(buf)));
	TEST_ASSERT_EQUAL_STRING("--", buf);
}

void test_oil_temp_none_shows_dashes(void) {
	telemetry_powertrain_t pt;
	memset(&pt, 0, sizeof(pt));
	pt.oil_temp = TELEM_FLOAT_NONE;
	TEST_ASSERT_EQUAL_STRING("--", render_key("powertrain.oil_temp_c", &pt));
	pt.oil_temp = 104.3f;
	TEST_ASSERT_EQUAL_STRING("104.3", render_key("powertrain.oil_temp_c", &pt));
}

void test_lookup_total_laps_uses_fmt_count(void) {
	const render_binding_entry_t *e = render_binding_lookup("session.total_laps");
	TEST_ASSERT_NOT_NULL(e);
	TEST_ASSERT_EQUAL(TELEM_PKT_SESSION, e->packet_type);
	TEST_ASSERT_EQUAL_PTR(fmt_count, e->formatter);
	TEST_ASSERT_EQUAL(offsetof(telemetry_session_t, total_laps), e->field_offset);
}

void test_total_laps_none_shows_dashes(void) {
	telemetry_session_t ses;
	memset(&ses, 0, sizeof(ses));
	ses.total_laps = TELEM_COUNT_NONE;
	TEST_ASSERT_EQUAL_STRING("--", render_key("session.total_laps", &ses));
	ses.total_laps = 30;
	TEST_ASSERT_EQUAL_STRING("30", render_key("session.total_laps", &ses));
}

/* 0 completed laps is a reading, so the lap counter has no placeholder. */
void test_current_lap_zero_is_a_reading(void) {
	const render_binding_entry_t *e = render_binding_lookup("session.current_lap");
	TEST_ASSERT_NOT_NULL(e);
	TEST_ASSERT_EQUAL_PTR(fmt_uint16, e->formatter);

	telemetry_session_t ses;
	memset(&ses, 0, sizeof(ses));
	TEST_ASSERT_EQUAL_STRING("0", render_key("session.current_lap", &ses));
	ses.current_lap = 7;
	TEST_ASSERT_EQUAL_STRING("7", render_key("session.current_lap", &ses));
}

void test_lookup_enums_use_fmt_enum(void) {
	const render_binding_entry_t *e = render_binding_lookup("tyres.compound");
	TEST_ASSERT_NOT_NULL(e);
	TEST_ASSERT_EQUAL(TELEM_PKT_TYRES, e->packet_type);
	TEST_ASSERT_EQUAL_PTR(fmt_enum, e->formatter);
	TEST_ASSERT_EQUAL(offsetof(telemetry_tyres_t, tyre_compound), e->field_offset);

	e = render_binding_lookup("session_id.session_type");
	TEST_ASSERT_NOT_NULL(e);
	TEST_ASSERT_EQUAL(TELEM_PKT_SESSION_ID, e->packet_type);
	TEST_ASSERT_EQUAL_PTR(fmt_enum, e->formatter);
	TEST_ASSERT_EQUAL(offsetof(telemetry_session_id_t, session_type), e->field_offset);
}

void test_compound_none_shows_dashes(void) {
	telemetry_tyres_t ty;
	memset(&ty, 0, sizeof(ty));
	ty.tyre_compound = TELEM_ENUM_NONE;
	TEST_ASSERT_EQUAL_STRING("--", render_key("tyres.compound", &ty));
	ty.tyre_compound = 1;
	TEST_ASSERT_EQUAL_STRING("1", render_key("tyres.compound", &ty));
	ty.tyre_compound = 0;
	TEST_ASSERT_EQUAL_STRING("0", render_key("tyres.compound", &ty));
}

void test_session_type_none_shows_dashes(void) {
	telemetry_session_id_t sid;
	memset(&sid, 0, sizeof(sid));
	sid.session_type = TELEM_ENUM_NONE;
	TEST_ASSERT_EQUAL_STRING("--", render_key("session_id.session_type", &sid));
	sid.session_type = 2;
	TEST_ASSERT_EQUAL_STRING("2", render_key("session_id.session_type", &sid));
}

/* ── Main ──────────────────────────────────────────────────────────────── */

int main(void) {
	UNITY_BEGIN();

	/* Binding lookup — powertrain */
	RUN_TEST(test_lookup_powertrain_rpm);
	RUN_TEST(test_lookup_powertrain_gear);
	RUN_TEST(test_lookup_powertrain_speed);
	RUN_TEST(test_lookup_powertrain_throttle);
	RUN_TEST(test_lookup_powertrain_fuel_used);
	RUN_TEST(test_fuel_used_text);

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

	/* Brake temperatures */
	RUN_TEST(test_lookup_electronics_brake_temps);
	RUN_TEST(test_brake_temps_render_their_own_corner);

	/* "No value" placeholders */
	RUN_TEST(test_time_none_shows_dashes);
	RUN_TEST(test_time_over_a_day_shows_dashes);
	RUN_TEST(test_every_time_binding_has_the_placeholder);
	RUN_TEST(test_float_none_shows_dashes_in_every_precision);
	RUN_TEST(test_infinite_float_shows_dashes);
	RUN_TEST(test_oil_temp_none_shows_dashes);
	RUN_TEST(test_lookup_total_laps_uses_fmt_count);
	RUN_TEST(test_total_laps_none_shows_dashes);
	RUN_TEST(test_current_lap_zero_is_a_reading);
	RUN_TEST(test_lookup_enums_use_fmt_enum);
	RUN_TEST(test_compound_none_shows_dashes);
	RUN_TEST(test_session_type_none_shows_dashes);

	return UNITY_END();
}
