/**
 * @file test_skin_binding.c
 * @brief Unit tests for skin_binding_resolve() and skin_binding_table_size().
 *
 * Verifies that every binding key documented in the PRD resolves to the
 * correct packet_type, field_offset, and formatter function pointer, and
 * that unknown keys are properly rejected.
 */

#include "unity.h"
#include "skin_binding.h"
#include "render_formatters.h"
#include "telemetry_protocol.h"
#include <stddef.h>
#include <limits.h>
#include <string.h>

void setUp(void)    {}
void tearDown(void) {}

/* ── Helpers ────────────────────────────────────────────────────────────── */

/**
 * Assert that @p key resolves and matches the expected values.
 * Passing SIZE_MAX for expected_offset means ctx = NULL (fmt_gear case).
 */
static void assert_binding(const char *key,
                            telemetry_packet_type_t expected_pkt,
                            size_t expected_offset,
                            render_fmt_fn_t expected_fmt) {
    skin_binding_info_t info;
    bool ok = skin_binding_resolve(key, &info);
    TEST_ASSERT_TRUE_MESSAGE(ok, key);
    TEST_ASSERT_EQUAL_INT(expected_pkt, info.packet_type);
    TEST_ASSERT_EQUAL_size_t(expected_offset, info.field_offset);
    TEST_ASSERT_EQUAL_PTR(expected_fmt, info.formatter);
}

/* ── Powertrain bindings ────────────────────────────────────────────────── */

void test_binding_powertrain_rpm(void) {
    assert_binding("powertrain.rpm",
                   TELEM_PKT_POWERTRAIN,
                   offsetof(telemetry_powertrain_t, rpm),
                   fmt_uint16);
}

void test_binding_powertrain_speed_kph(void) {
    assert_binding("powertrain.speed_kph",
                   TELEM_PKT_POWERTRAIN,
                   offsetof(telemetry_powertrain_t, speed_kph),
                   fmt_float0);
}

void test_binding_powertrain_gear(void) {
    /* gear uses the whole struct → field_offset should be SIZE_MAX */
    assert_binding("powertrain.gear",
                   TELEM_PKT_POWERTRAIN,
                   SIZE_MAX,
                   fmt_gear);
}

void test_binding_powertrain_fuel_kg(void) {
    assert_binding("powertrain.fuel_kg",
                   TELEM_PKT_POWERTRAIN,
                   offsetof(telemetry_powertrain_t, fuel_kg),
                   fmt_float1);
}

void test_binding_powertrain_water_temp_c(void) {
    assert_binding("powertrain.water_temp_c",
                   TELEM_PKT_POWERTRAIN,
                   offsetof(telemetry_powertrain_t, water_temp_c),
                   fmt_float1);
}

void test_binding_powertrain_throttle_pct(void) {
    assert_binding("powertrain.throttle_pct",
                   TELEM_PKT_POWERTRAIN,
                   offsetof(telemetry_powertrain_t, throttle_pct),
                   fmt_uint8);
}

void test_binding_powertrain_brake_pct(void) {
    assert_binding("powertrain.brake_pct",
                   TELEM_PKT_POWERTRAIN,
                   offsetof(telemetry_powertrain_t, brake_pct),
                   fmt_uint8);
}

void test_binding_powertrain_clutch_pct(void) {
    assert_binding("powertrain.clutch_pct",
                   TELEM_PKT_POWERTRAIN,
                   offsetof(telemetry_powertrain_t, clutch_pct),
                   fmt_uint8);
}

/* ── Session bindings ───────────────────────────────────────────────────── */

void test_binding_session_current_lap_time_ms(void) {
    assert_binding("session.current_lap_time_ms",
                   TELEM_PKT_SESSION,
                   offsetof(telemetry_session_t, current_lap_time_ms),
                   fmt_uint32);
}

void test_binding_session_best_lap_time_ms(void) {
    assert_binding("session.best_lap_time_ms",
                   TELEM_PKT_SESSION,
                   offsetof(telemetry_session_t, best_lap_time_ms),
                   fmt_uint32);
}

void test_binding_session_last_lap_time_ms(void) {
    assert_binding("session.last_lap_time_ms",
                   TELEM_PKT_SESSION,
                   offsetof(telemetry_session_t, last_lap_time_ms),
                   fmt_uint32);
}

void test_binding_session_current_lap(void) {
    assert_binding("session.current_lap",
                   TELEM_PKT_SESSION,
                   offsetof(telemetry_session_t, current_lap),
                   fmt_uint16);
}

void test_binding_session_position(void) {
    assert_binding("session.position",
                   TELEM_PKT_SESSION,
                   offsetof(telemetry_session_t, position),
                   fmt_int16);
}

/* ── Electronics bindings ───────────────────────────────────────────────── */

void test_binding_electronics_abs_level(void) {
    assert_binding("electronics.abs_level",
                   TELEM_PKT_ELECTRONICS,
                   offsetof(telemetry_electronics_t, abs_level),
                   fmt_uint8);
}

void test_binding_electronics_tc_level(void) {
    assert_binding("electronics.tc_level",
                   TELEM_PKT_ELECTRONICS,
                   offsetof(telemetry_electronics_t, tc_level),
                   fmt_uint8);
}

void test_binding_electronics_engine_map(void) {
    assert_binding("electronics.engine_map",
                   TELEM_PKT_ELECTRONICS,
                   offsetof(telemetry_electronics_t, engine_map),
                   fmt_uint8);
}

/* ── Unknown / error cases ─────────────────────────────────────────────── */

void test_binding_unknown_key(void) {
    skin_binding_info_t info;
    TEST_ASSERT_FALSE(skin_binding_resolve("powertrain.unknown_field", &info));
}

void test_binding_empty_key(void) {
    skin_binding_info_t info;
    TEST_ASSERT_FALSE(skin_binding_resolve("", &info));
}

void test_binding_null_key(void) {
    skin_binding_info_t info;
    TEST_ASSERT_FALSE(skin_binding_resolve(NULL, &info));
}

void test_binding_null_out(void) {
    TEST_ASSERT_FALSE(skin_binding_resolve("powertrain.rpm", NULL));
}

void test_binding_both_null(void) {
    TEST_ASSERT_FALSE(skin_binding_resolve(NULL, NULL));
}

void test_binding_partial_key(void) {
    skin_binding_info_t info;
    /* "powertrain" without the field part must not match */
    TEST_ASSERT_FALSE(skin_binding_resolve("powertrain", &info));
}

void test_binding_wrong_category(void) {
    skin_binding_info_t info;
    TEST_ASSERT_FALSE(skin_binding_resolve("vehicle.rpm", &info));
}

/* ── Table metadata ─────────────────────────────────────────────────────── */

void test_binding_table_size_equals_16(void) {
    /* PRD mandates exactly 16 binding keys */
    TEST_ASSERT_EQUAL_size_t(16, skin_binding_table_size());
}

void test_binding_resolve_does_not_write_on_failure(void) {
    skin_binding_info_t info;
    memset(&info, 0xAB, sizeof(info));  /* poison */
    bool ok = skin_binding_resolve("bad.key", &info);
    TEST_ASSERT_FALSE(ok);
    /* The struct must be unchanged because we never write on failure */
    uint8_t expected[sizeof(info)];
    memset(expected, 0xAB, sizeof(expected));
    TEST_ASSERT_EQUAL_MEMORY(expected, &info, sizeof(info));
}

/* ── Main ───────────────────────────────────────────────────────────────── */

int main(void) {
    UNITY_BEGIN();

    /* Powertrain */
    RUN_TEST(test_binding_powertrain_rpm);
    RUN_TEST(test_binding_powertrain_speed_kph);
    RUN_TEST(test_binding_powertrain_gear);
    RUN_TEST(test_binding_powertrain_fuel_kg);
    RUN_TEST(test_binding_powertrain_water_temp_c);
    RUN_TEST(test_binding_powertrain_throttle_pct);
    RUN_TEST(test_binding_powertrain_brake_pct);
    RUN_TEST(test_binding_powertrain_clutch_pct);

    /* Session */
    RUN_TEST(test_binding_session_current_lap_time_ms);
    RUN_TEST(test_binding_session_best_lap_time_ms);
    RUN_TEST(test_binding_session_last_lap_time_ms);
    RUN_TEST(test_binding_session_current_lap);
    RUN_TEST(test_binding_session_position);

    /* Electronics */
    RUN_TEST(test_binding_electronics_abs_level);
    RUN_TEST(test_binding_electronics_tc_level);
    RUN_TEST(test_binding_electronics_engine_map);

    /* Error paths */
    RUN_TEST(test_binding_unknown_key);
    RUN_TEST(test_binding_empty_key);
    RUN_TEST(test_binding_null_key);
    RUN_TEST(test_binding_null_out);
    RUN_TEST(test_binding_both_null);
    RUN_TEST(test_binding_partial_key);
    RUN_TEST(test_binding_wrong_category);

    /* Metadata */
    RUN_TEST(test_binding_table_size_equals_16);
    RUN_TEST(test_binding_resolve_does_not_write_on_failure);

    return UNITY_END();
}
