/**
 * @file test_render_bindings.c
 * @brief Unit tests for the render engine's binding/screen debug metadata.
 *
 * Built with CONFIG_RENDER_ENGINE_DEBUG=1 (see tests/CMakeLists.txt), so the
 * binding name, owning screen and update counters are compiled in.
 */

#include "lvgl.h" /* test stub — provides lv_obj_t and lv_obj_get_screen() */
#include "render_engine.h"
#include "render_formatters.h"
#include "telemetry_protocol.h"
#include "unity.h"
#include <stddef.h>
#include <string.h>

static render_engine_t engine;

/* Two fake screens and the widgets parented to them. The lvgl.h test stub
 * resolves lv_obj_get_screen() to `parent`, or to the object itself when it
 * has none. */
static lv_obj_t screen_a;
static lv_obj_t screen_b;
static lv_obj_t widget_a;
static lv_obj_t widget_b;

static int cb_calls;
static char cb_last_text[RENDER_MAX_TEXT_LEN];

static void spy_update_cb(render_target_t target, const char *text) {
	(void)target;
	cb_calls++;
	strncpy(cb_last_text, text, sizeof(cb_last_text) - 1);
	cb_last_text[sizeof(cb_last_text) - 1] = '\0';
}

void setUp(void) {
	render_engine_init(&engine);

	memset(&screen_a, 0, sizeof(screen_a));
	memset(&screen_b, 0, sizeof(screen_b));
	memset(&widget_a, 0, sizeof(widget_a));
	memset(&widget_b, 0, sizeof(widget_b));
	widget_a.parent = &screen_a;
	widget_b.parent = &screen_b;

	cb_calls = 0;
	cb_last_text[0] = '\0';
}

void tearDown(void) {}

static void bind_rpm(render_target_t target, const char *name) {
	render_engine_bind(&engine, target, TELEM_PKT_POWERTRAIN, fmt_uint16,
					   (const void *)(size_t)offsetof(telemetry_powertrain_t, rpm), spy_update_cb, name);
}

/* ── Metadata captured at bind time ─────────────────────────────────────── */

void test_bind_records_name_and_screen(void) {
	bind_rpm(&widget_a, "powertrain.rpm");

	TEST_ASSERT_EQUAL_UINT(1, engine.count);
	TEST_ASSERT_EQUAL_STRING("powertrain.rpm", engine.bindings[0].name);
	TEST_ASSERT_EQUAL_PTR(&screen_a, engine.bindings[0].screen);
	TEST_ASSERT_EQUAL_UINT32(0, engine.bindings[0].update_count);
}

void test_bind_accepts_null_name(void) {
	bind_rpm(&widget_a, NULL);

	TEST_ASSERT_EQUAL_UINT(1, engine.count);
	TEST_ASSERT_NULL(engine.bindings[0].name);
}

void test_bindings_are_attributed_to_their_own_screen(void) {
	bind_rpm(&widget_a, "powertrain.rpm");
	bind_rpm(&widget_b, "powertrain.rpm");

	TEST_ASSERT_EQUAL_PTR(&screen_a, engine.bindings[0].screen);
	TEST_ASSERT_EQUAL_PTR(&screen_b, engine.bindings[1].screen);
}

/* ── Update counters ────────────────────────────────────────────────────── */

void test_update_count_increments_only_on_change(void) {
	bind_rpm(&widget_a, "powertrain.rpm");

	telemetry_powertrain_t pt = {0};
	pt.rpm = 7000;
	render_engine_update(&engine, TELEM_PKT_POWERTRAIN, &pt);
	TEST_ASSERT_EQUAL_UINT32(1, engine.bindings[0].update_count);
	TEST_ASSERT_EQUAL_INT(1, cb_calls);
	TEST_ASSERT_EQUAL_STRING("7000", cb_last_text);

	/* Same value again — formatted text unchanged, so no callback, no count. */
	render_engine_update(&engine, TELEM_PKT_POWERTRAIN, &pt);
	TEST_ASSERT_EQUAL_UINT32(1, engine.bindings[0].update_count);
	TEST_ASSERT_EQUAL_INT(1, cb_calls);

	pt.rpm = 7100;
	render_engine_update(&engine, TELEM_PKT_POWERTRAIN, &pt);
	TEST_ASSERT_EQUAL_UINT32(2, engine.bindings[0].update_count);
	TEST_ASSERT_EQUAL_INT(2, cb_calls);
}

void test_update_ignores_other_packet_types(void) {
	bind_rpm(&widget_a, "powertrain.rpm");

	telemetry_powertrain_t pt = {0};
	pt.rpm = 7000;
	render_engine_update(&engine, TELEM_PKT_TYRES, &pt);

	TEST_ASSERT_EQUAL_UINT32(0, engine.bindings[0].update_count);
	TEST_ASSERT_EQUAL_INT(0, cb_calls);
}

/* ── Overflow accounting ────────────────────────────────────────────────── */

void test_overflow_is_counted_and_table_intact(void) {
	for (int i = 0; i < RENDER_MAX_BINDINGS + 6; i++) {
		bind_rpm(&widget_a, "powertrain.rpm");
	}

	TEST_ASSERT_EQUAL_UINT(RENDER_MAX_BINDINGS, engine.count);
	TEST_ASSERT_EQUAL_UINT(6, engine.dropped);
	/* Last accepted slot is still a valid binding. */
	TEST_ASSERT_EQUAL_STRING("powertrain.rpm", engine.bindings[RENDER_MAX_BINDINGS - 1].name);
	TEST_ASSERT_EQUAL_PTR(&screen_a, engine.bindings[RENDER_MAX_BINDINGS - 1].screen);
}

/* ── Screen registry ────────────────────────────────────────────────────── */

void test_screen_name_lookup(void) {
	render_engine_register_screen(&engine, &screen_a, "Powertrain");
	render_engine_register_screen(&engine, &screen_b, "Tyres");

	TEST_ASSERT_EQUAL_UINT(2, engine.screen_count);
	TEST_ASSERT_EQUAL_STRING("Powertrain", render_engine_screen_name(&engine, &screen_a));
	TEST_ASSERT_EQUAL_STRING("Tyres", render_engine_screen_name(&engine, &screen_b));
}

void test_unregistered_screen_reports_question_mark(void) {
	render_engine_register_screen(&engine, &screen_a, "Powertrain");

	TEST_ASSERT_EQUAL_STRING("?", render_engine_screen_name(&engine, &screen_b));
	TEST_ASSERT_EQUAL_STRING("?", render_engine_screen_name(&engine, NULL));
}

void test_long_screen_name_is_truncated(void) {
	const char *long_name = "0123456789012345678901234567890123456789";
	render_engine_register_screen(&engine, &screen_a, long_name);

	const char *stored = render_engine_screen_name(&engine, &screen_a);
	TEST_ASSERT_EQUAL_UINT(RENDER_MAX_NAME_LEN - 1, strlen(stored));
	TEST_ASSERT_EQUAL_STRING_LEN(long_name, stored, RENDER_MAX_NAME_LEN - 1);
}

void test_screen_registry_overflow_is_ignored(void) {
	static lv_obj_t screens[RENDER_MAX_SCREENS + 3];
	for (int i = 0; i < RENDER_MAX_SCREENS + 3; i++) {
		render_engine_register_screen(&engine, &screens[i], "screen");
	}

	TEST_ASSERT_EQUAL_UINT(RENDER_MAX_SCREENS, engine.screen_count);
	TEST_ASSERT_EQUAL_STRING("?", render_engine_screen_name(&engine, &screens[RENDER_MAX_SCREENS]));
}

/* ── Dump is safe to call in any state ──────────────────────────────────── */

void test_dump_handles_empty_and_unnamed_bindings(void) {
	render_engine_dump_bindings(&engine); /* empty engine */

	bind_rpm(&widget_a, NULL); /* no name, unregistered screen */
	render_engine_dump_bindings(&engine);
	render_engine_dump_bindings(NULL);

	TEST_ASSERT_EQUAL_UINT(1, engine.count);
}

int main(void) {
	UNITY_BEGIN();

	RUN_TEST(test_bind_records_name_and_screen);
	RUN_TEST(test_bind_accepts_null_name);
	RUN_TEST(test_bindings_are_attributed_to_their_own_screen);

	RUN_TEST(test_update_count_increments_only_on_change);
	RUN_TEST(test_update_ignores_other_packet_types);

	RUN_TEST(test_overflow_is_counted_and_table_intact);

	RUN_TEST(test_screen_name_lookup);
	RUN_TEST(test_unregistered_screen_reports_question_mark);
	RUN_TEST(test_long_screen_name_is_truncated);
	RUN_TEST(test_screen_registry_overflow_is_ignored);

	RUN_TEST(test_dump_handles_empty_and_unnamed_bindings);

	return UNITY_END();
}
