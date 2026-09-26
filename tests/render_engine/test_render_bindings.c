/**
 * @file test_render_bindings.c
 * @brief Unit tests for render engine binding, dispatch and debug metadata.
 *
 * Compiled twice (see tests/CMakeLists.txt):
 *
 *   test_render_bindings          — CONFIG_RENDER_ENGINE_DEBUG=1
 *   test_render_bindings_release  — flag off, i.e. the shipping configuration
 *
 * The flag changes the layout of render_engine_t and render_binding_t, so the
 * only way to know both configurations still build and behave is to build both.
 * Everything outside the RENDER_ENGINE_DEBUG guards below must hold either way;
 * the guarded blocks cover the instrumentation itself.
 */

#include "lvgl.h" /* test stub — provides lv_obj_t, screen ownership and the active screen */
#include "render_debug.h"
#include "render_engine.h"
#include "render_formatters.h"
#include "telemetry_consumer.h"
#include "telemetry_protocol.h"
#include "unity.h"
#include <stddef.h>
#include <string.h>

static render_engine_t engine;

/* Two fake screens and the widgets parented to them. The lvgl.h test stub
 * resolves lv_obj_get_screen() to `parent`, or to the object itself when it
 * has none. screen_a is the active one unless a test says otherwise. */
static lv_obj_t screen_a;
static lv_obj_t screen_b;
static lv_obj_t widget_a;
static lv_obj_t widget_a2; /* second widget on screen_a */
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
	telemetry_consumer_init(); /* empty snapshot, no dirty bits */

	memset(&screen_a, 0, sizeof(screen_a));
	memset(&screen_b, 0, sizeof(screen_b));
	memset(&widget_a, 0, sizeof(widget_a));
	memset(&widget_a2, 0, sizeof(widget_a2));
	memset(&widget_b, 0, sizeof(widget_b));
	widget_a.parent = &screen_a;
	widget_a2.parent = &screen_a;
	widget_b.parent = &screen_b;

	lv_screen_load(&screen_a);

	cb_calls = 0;
	cb_last_text[0] = '\0';
}

void tearDown(void) { lv_screen_load(NULL); }

static void bind_rpm(render_target_t target, const char *name) {
	render_engine_bind(&engine, target, TELEM_PKT_POWERTRAIN, fmt_uint16,
					   (const void *)(size_t)offsetof(telemetry_powertrain_t, rpm), spy_update_cb, name);
}

static void update_rpm(uint16_t rpm) {
	telemetry_powertrain_t pt = {0};
	pt.rpm = rpm;
	render_engine_update(&engine, TELEM_PKT_POWERTRAIN, &pt);
}

/* ── Binding table ──────────────────────────────────────────────────────── */

void test_bind_appends_to_table(void) {
	bind_rpm(&widget_a, "powertrain.rpm");
	bind_rpm(&widget_b, "powertrain.rpm");

	TEST_ASSERT_EQUAL_UINT(2, engine.count);
	TEST_ASSERT_EQUAL_PTR(&widget_a, engine.bindings[0].target);
	TEST_ASSERT_EQUAL_PTR(&widget_b, engine.bindings[1].target);
}

void test_bind_accepts_null_name(void) {
	bind_rpm(&widget_a, NULL);

	TEST_ASSERT_EQUAL_UINT(1, engine.count);
}

void test_init_clears_a_dirty_engine(void) {
	bind_rpm(&widget_a, "powertrain.rpm");
	update_rpm(7000);

	render_engine_init(&engine);

	TEST_ASSERT_EQUAL_UINT(0, engine.count);
}

/* ── Dispatch and cache ─────────────────────────────────────────────────── */

void test_update_applies_only_on_change(void) {
	bind_rpm(&widget_a, "powertrain.rpm");

	update_rpm(7000);
	TEST_ASSERT_EQUAL_INT(1, cb_calls);
	TEST_ASSERT_EQUAL_STRING("7000", cb_last_text);

	/* Same value again — formatted text unchanged, so no callback. */
	update_rpm(7000);
	TEST_ASSERT_EQUAL_INT(1, cb_calls);

	update_rpm(7100);
	TEST_ASSERT_EQUAL_INT(2, cb_calls);
	TEST_ASSERT_EQUAL_STRING("7100", cb_last_text);
}

void test_update_ignores_other_packet_types(void) {
	bind_rpm(&widget_a, "powertrain.rpm");

	telemetry_powertrain_t pt = {0};
	pt.rpm = 7000;
	render_engine_update(&engine, TELEM_PKT_TYRES, &pt);

	TEST_ASSERT_EQUAL_INT(0, cb_calls);
}

void test_update_skips_bindings_on_inactive_screens(void) {
	bind_rpm(&widget_b, "powertrain.rpm"); /* lives on screen_b */

	update_rpm(7000);
	TEST_ASSERT_EQUAL_INT(0, cb_calls);

	lv_screen_load(&screen_b);
	update_rpm(7000);
	TEST_ASSERT_EQUAL_INT(1, cb_calls);
	TEST_ASSERT_EQUAL_STRING("7000", cb_last_text);
}

void test_update_tolerates_a_null_callback(void) {
	render_engine_bind(&engine, &widget_a, TELEM_PKT_POWERTRAIN, fmt_uint16,
					   (const void *)(size_t)offsetof(telemetry_powertrain_t, rpm), NULL, "powertrain.rpm");

	update_rpm(7000);

	/* The cache is still primed, so a repeat is still suppressed. */
	TEST_ASSERT_EQUAL_STRING("7000", engine.bindings[0].cache);
}

/* ── Overflow ───────────────────────────────────────────────────────────── */

void test_overflow_caps_the_table(void) {
	for (int i = 0; i < RENDER_MAX_BINDINGS + 6; i++) {
		bind_rpm(&widget_a, "powertrain.rpm");
	}

	TEST_ASSERT_EQUAL_UINT(RENDER_MAX_BINDINGS, engine.count);
	/* Last accepted slot is still a usable binding. */
	TEST_ASSERT_EQUAL_PTR(&widget_a, engine.bindings[RENDER_MAX_BINDINGS - 1].target);
}

/* ── Teardown (reset_bindings) ──────────────────────────────────────────── */

void test_reset_bindings_empties_the_table(void) {
	bind_rpm(&widget_a, "powertrain.rpm");
	bind_rpm(&widget_b, "powertrain.rpm");
	update_rpm(7000);

	render_engine_reset_bindings(&engine);

	TEST_ASSERT_EQUAL_UINT(0, engine.count);
	TEST_ASSERT_NULL(engine.bindings[0].target);
	TEST_ASSERT_NULL(engine.bindings[1].target);
}

void test_reset_bindings_stops_dispatch(void) {
	bind_rpm(&widget_a, "powertrain.rpm");

	render_engine_reset_bindings(&engine);
	update_rpm(7000);

	/* Nothing is dereferenced and nothing is written: the whole point, since
	 * the targets are deleted right after the reset. */
	TEST_ASSERT_EQUAL_INT(0, cb_calls);
}

void test_reset_bindings_lets_a_rebuild_start_from_zero(void) {
	/* A reload without the reset used to append onto the dead bindings until
	 * the table overflowed after a few cycles. */
	for (int cycle = 0; cycle < 8; cycle++) {
		for (int i = 0; i < 20; i++) {
			bind_rpm(&widget_a, "powertrain.rpm");
		}
		render_engine_reset_bindings(&engine);
	}

	bind_rpm(&widget_a, "powertrain.rpm");
	TEST_ASSERT_EQUAL_UINT(1, engine.count);
	TEST_ASSERT_EQUAL_PTR(&widget_a, engine.bindings[0].target);
}

void test_reset_bindings_is_safe_on_empty_and_null(void) {
	render_engine_reset_bindings(&engine); /* nothing bound yet */
	render_engine_reset_bindings(NULL);

	TEST_ASSERT_EQUAL_UINT(0, engine.count);
}

/* ── Poll vs. refresh_all ───────────────────────────────────────────────── */

/* Feed one framed packet through the real parser, as the UART task would. */
static void feed_packet(uint8_t type, const void *payload, uint8_t len) {
	uint8_t crc_buf[2 + TELEMETRY_MAX_PAYLOAD];
	crc_buf[0] = type;
	crc_buf[1] = len;
	memcpy(&crc_buf[2], payload, len);

	telemetry_consumer_feed_byte(TELEMETRY_START_BYTE_1);
	telemetry_consumer_feed_byte(TELEMETRY_START_BYTE_2);
	for (uint8_t i = 0; i < (uint8_t)(2 + len); i++) {
		telemetry_consumer_feed_byte(crc_buf[i]);
	}
	TEST_ASSERT_EQUAL(TELEM_PACKET_READY, telemetry_consumer_feed_byte(telemetry_crc8(crc_buf, (uint8_t)(2 + len))));
}

static void feed_rpm(uint16_t rpm) {
	telemetry_powertrain_t pt = {0};
	pt.rpm = rpm;
	feed_packet(TELEM_PKT_POWERTRAIN, &pt, sizeof(pt));
}

/* The skin-switch bug refresh_all exists for: the group was consumed by the
 * previous skin's poll, so a rebuilt widget sees no dirty bit and would keep
 * its static text until the next packet of that group. */
void test_poll_misses_a_rebuilt_binding_but_refresh_all_does_not(void) {
	feed_rpm(7000);
	bind_rpm(&widget_a, "powertrain.rpm");
	TEST_ASSERT_EQUAL_INT(1, render_engine_poll_telemetry(&engine));
	TEST_ASSERT_EQUAL_INT(1, cb_calls);

	/* Skin switch: old bindings gone, a new widget bound in their place. */
	render_engine_reset_bindings(&engine);
	bind_rpm(&widget_a2, "powertrain.rpm");

	TEST_ASSERT_EQUAL_INT(0, render_engine_poll_telemetry(&engine));
	TEST_ASSERT_EQUAL_INT(1, cb_calls);

	TEST_ASSERT_EQUAL_INT(1, render_engine_refresh_all(&engine));
	TEST_ASSERT_EQUAL_INT(2, cb_calls);
	TEST_ASSERT_EQUAL_STRING("7000", cb_last_text);
}

void test_refresh_all_skips_groups_never_received(void) {
	bind_rpm(&widget_a, "powertrain.rpm");

	TEST_ASSERT_EQUAL_INT(0, render_engine_refresh_all(&engine));
	TEST_ASSERT_EQUAL_INT(0, cb_calls);
}

void test_refresh_all_counts_every_valid_group(void) {
	feed_rpm(7000);
	telemetry_session_id_t sid = {0};
	memcpy(sid.track_name, "Monza", 5);
	feed_packet(TELEM_PKT_SESSION_ID, &sid, sizeof(sid));

	TEST_ASSERT_EQUAL_INT(2, render_engine_refresh_all(&engine));
}

/* A packet that arrives before the refresh is still due for the next poll —
 * refresh_all must not swallow it. */
void test_refresh_all_leaves_dirty_bits_pending(void) {
	bind_rpm(&widget_a, "powertrain.rpm");
	feed_rpm(7000);

	render_engine_refresh_all(&engine);

	TEST_ASSERT_EQUAL_UINT32(DIRTY_POWERTRAIN, telemetry_consumer_take_dirty() & DIRTY_POWERTRAIN);
}

/* ── Debug surfaces are callable in either configuration ────────────────── */

void test_debug_entry_points_are_safe_to_call(void) {
	bind_rpm(&widget_a, "powertrain.rpm");

	render_engine_register_screen(&engine, &screen_a, "Powertrain");
	render_engine_set_trace(&engine, true);
	update_rpm(7000);
	render_engine_set_trace(&engine, false);
	render_engine_dump_bindings(&engine);
	render_engine_dump_bindings(NULL);
	render_engine_reset_stats(&engine);
	render_engine_reset_stats(NULL);

	TEST_ASSERT_EQUAL_UINT(1, engine.count);
	TEST_ASSERT_EQUAL_INT(1, cb_calls);
}

#if RENDER_ENGINE_DEBUG

/* ── Metadata captured at bind time ─────────────────────────────────────── */

void test_bind_records_name_and_screen(void) {
	bind_rpm(&widget_a, "powertrain.rpm");

	TEST_ASSERT_EQUAL_STRING("powertrain.rpm", engine.bindings[0].name);
	TEST_ASSERT_EQUAL_PTR(&screen_a, engine.bindings[0].screen);
	TEST_ASSERT_EQUAL_UINT32(0, engine.bindings[0].update_count);
}

void test_bind_records_null_name_as_null(void) {
	bind_rpm(&widget_a, NULL);

	TEST_ASSERT_NULL(engine.bindings[0].name);
}

void test_bindings_are_attributed_to_their_own_screen(void) {
	bind_rpm(&widget_a, "powertrain.rpm");
	bind_rpm(&widget_b, "powertrain.rpm");

	TEST_ASSERT_EQUAL_PTR(&screen_a, engine.bindings[0].screen);
	TEST_ASSERT_EQUAL_PTR(&screen_b, engine.bindings[1].screen);
}

/* ── Counters ───────────────────────────────────────────────────────────── */

void test_update_count_increments_only_on_change(void) {
	bind_rpm(&widget_a, "powertrain.rpm");

	update_rpm(7000);
	TEST_ASSERT_EQUAL_UINT32(1, engine.bindings[0].update_count);

	update_rpm(7000);
	TEST_ASSERT_EQUAL_UINT32(1, engine.bindings[0].update_count);

	update_rpm(7100);
	TEST_ASSERT_EQUAL_UINT32(2, engine.bindings[0].update_count);
}

void test_stats_separate_examined_from_evaluated(void) {
	bind_rpm(&widget_a, "powertrain.rpm"); /* active screen   */
	bind_rpm(&widget_b, "powertrain.rpm"); /* inactive screen */

	update_rpm(7000);

	TEST_ASSERT_EQUAL_UINT32(1, engine.stats.calls);
	TEST_ASSERT_EQUAL_UINT32(2, engine.stats.examined);
	TEST_ASSERT_EQUAL_UINT32(1, engine.stats.evaluated); /* screen_b filtered out */
	TEST_ASSERT_EQUAL_UINT32(1, engine.stats.applied);
}

void test_reset_stats_clears_totals_and_per_binding_counts(void) {
	bind_rpm(&widget_a, "powertrain.rpm");
	update_rpm(7000);

	render_engine_reset_stats(&engine);

	TEST_ASSERT_EQUAL_UINT32(0, engine.stats.calls);
	TEST_ASSERT_EQUAL_UINT32(0, engine.stats.applied);
	TEST_ASSERT_EQUAL_UINT32(0, engine.bindings[0].update_count);
}

void test_overflow_is_counted(void) {
	for (int i = 0; i < RENDER_MAX_BINDINGS + 6; i++) {
		bind_rpm(&widget_a, "powertrain.rpm");
	}

	TEST_ASSERT_EQUAL_UINT(6, engine.dropped);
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

void test_reset_bindings_clears_the_screen_registry(void) {
	render_engine_register_screen(&engine, &screen_a, "Powertrain");
	render_engine_register_screen(&engine, &screen_b, "Tyres");
	bind_rpm(&widget_a, "powertrain.rpm");

	render_engine_reset_bindings(&engine);

	TEST_ASSERT_EQUAL_UINT(0, engine.screen_count);
	/* Left registered, the entries would keep naming deleted screens — and a
	 * recycled heap address could be matched to the previous skin's name. */
	TEST_ASSERT_EQUAL_STRING("?", render_engine_screen_name(&engine, &screen_a));
}

void test_reset_bindings_clears_the_dropped_counter(void) {
	for (int i = 0; i < RENDER_MAX_BINDINGS + 3; i++) {
		bind_rpm(&widget_a, "powertrain.rpm");
	}
	TEST_ASSERT_EQUAL_UINT(3, engine.dropped);

	render_engine_reset_bindings(&engine);

	TEST_ASSERT_EQUAL_UINT(0, engine.dropped);
}

void test_reset_bindings_keeps_cumulative_stats(void) {
	bind_rpm(&widget_a, "powertrain.rpm");
	update_rpm(7000);
	uint32_t calls = engine.stats.calls;
	TEST_ASSERT_GREATER_THAN_UINT32(0, calls);

	render_engine_reset_bindings(&engine);

	/* stats are cost counters with their own reset; a skin swap is not a
	 * reason to lose them. */
	TEST_ASSERT_EQUAL_UINT32(calls, engine.stats.calls);
}

/* The registry filling up is what made the third load of a 4-screen skin stop
 * registering entirely; with the reset in place every cycle starts empty. */
void test_screen_registry_survives_repeated_cycles(void) {
	for (int cycle = 0; cycle < 5; cycle++) {
		render_engine_reset_bindings(&engine);
		render_engine_register_screen(&engine, &screen_a, "Powertrain");
		render_engine_register_screen(&engine, &screen_b, "Tyres");
	}

	TEST_ASSERT_EQUAL_UINT(2, engine.screen_count);
	TEST_ASSERT_EQUAL_STRING("Tyres", render_engine_screen_name(&engine, &screen_b));
}

/* ── Debug overlay state across a skin rebuild ──────────────────────────── */

/* The overlay refreshes on its own LVGL timer and keeps two arrays indexed by
 * binding index. After a rebuild index i is a different widget, so both have to
 * be dropped with the bindings: otherwise highlighted[i] is stuck true and the
 * new widget never gets its outline, while prev_counts[i] is non-zero against a
 * fresh update_count of 0 and the first sample reports a burst that never
 * happened.
 *
 * The stub's lv_timer_create() hands back the callback instead of scheduling
 * it, so the refresh can be stepped here by hand. */
static void refresh_overlay(void) {
	TEST_ASSERT_NOT_NULL(lv_stub_timer_cb);
	lv_stub_timer_cb(NULL);
}

void test_overlay_rehighlights_after_a_rebuild(void) {
	render_debug_overlay_create(&engine);

	bind_rpm(&widget_a, "powertrain.rpm");
	update_rpm(7000);
	refresh_overlay();

	/* Changed on the active screen, so index 0 was outlined. */
	TEST_ASSERT_EQUAL_INT(LV_OPA_COVER, widget_a.outline_opa);

	/* Skin swap: bindings dropped (index 0 is now free), widgets deleted, a
	 * new skin built onto a different widget that lands on the same index. */
	render_engine_reset_bindings(&engine);

	bind_rpm(&widget_a2, "powertrain.rpm");
	update_rpm(7100);
	refresh_overlay();

	/* Index 0 describes widget_a2 now. If the overlay had kept highlighted[0]
	 * set from the previous skin, set_highlight() would early-return here and
	 * the new widget would never be outlined. */
	TEST_ASSERT_EQUAL_INT(LV_OPA_COVER, widget_a2.outline_opa);
	TEST_ASSERT_GREATER_THAN_UINT(0, widget_a2.outline_writes);
}

void test_overlay_reports_no_phantom_burst_after_a_rebuild(void) {
	render_debug_overlay_create(&engine);

	bind_rpm(&widget_a, "powertrain.rpm");
	for (int i = 0; i < 4; i++) {
		update_rpm((uint16_t)(7000 + i * 100));
	}
	refresh_overlay(); /* prev_counts[0] = 4, highlighted[0] = true  */
	refresh_overlay(); /* no change since: highlighted[0] back to false */

	/* Isolates the counter from the highlight flag — the two stale arrays would
	 * otherwise mask each other and this would pass either way. */
	render_engine_reset_bindings(&engine);

	/* A fresh binding starts at update_count 0. Against a stale prev_counts[0]
	 * of 4 the first sample reads as a change that never happened, and the new
	 * widget is outlined without anything having moved. */
	bind_rpm(&widget_a2, "powertrain.rpm");
	widget_a2.outline_writes = 0;
	refresh_overlay();

	TEST_ASSERT_EQUAL_UINT32(0, engine.bindings[0].update_count);
	TEST_ASSERT_EQUAL_UINT(0, widget_a2.outline_writes);
}

void test_overlay_reset_touches_no_widget(void) {
	render_debug_overlay_create(&engine);

	bind_rpm(&widget_a, "powertrain.rpm");
	update_rpm(7000);
	refresh_overlay();

	widget_a.outline_writes = 0;
	render_debug_overlay_reset();

	/* Clearing the outlines by restyling would be a use-after-free: the reset
	 * runs while the targets are being torn down. The outlines die with the
	 * widgets instead. */
	TEST_ASSERT_EQUAL_UINT(0, widget_a.outline_writes);
}

void test_dump_handles_empty_and_unnamed_bindings(void) {
	render_engine_dump_bindings(&engine); /* empty engine */

	bind_rpm(&widget_a, NULL); /* no name, unregistered screen */
	render_engine_dump_bindings(&engine);

	TEST_ASSERT_EQUAL_UINT(1, engine.count);
}

#else /* !RENDER_ENGINE_DEBUG */

/* ── The no-op shims stand in for the real thing ────────────────────────── */

void test_screen_name_is_always_unknown(void) {
	render_engine_register_screen(&engine, &screen_a, "Powertrain");

	TEST_ASSERT_EQUAL_STRING("?", render_engine_screen_name(&engine, &screen_a));
	TEST_ASSERT_EQUAL_STRING("?", render_engine_screen_name(&engine, NULL));
}

#endif /* RENDER_ENGINE_DEBUG */

int main(void) {
	UNITY_BEGIN();

	RUN_TEST(test_bind_appends_to_table);
	RUN_TEST(test_bind_accepts_null_name);
	RUN_TEST(test_init_clears_a_dirty_engine);

	RUN_TEST(test_update_applies_only_on_change);
	RUN_TEST(test_update_ignores_other_packet_types);
	RUN_TEST(test_update_skips_bindings_on_inactive_screens);
	RUN_TEST(test_update_tolerates_a_null_callback);

	RUN_TEST(test_overflow_caps_the_table);

	RUN_TEST(test_reset_bindings_empties_the_table);
	RUN_TEST(test_reset_bindings_stops_dispatch);
	RUN_TEST(test_reset_bindings_lets_a_rebuild_start_from_zero);
	RUN_TEST(test_reset_bindings_is_safe_on_empty_and_null);

	RUN_TEST(test_poll_misses_a_rebuilt_binding_but_refresh_all_does_not);
	RUN_TEST(test_refresh_all_skips_groups_never_received);
	RUN_TEST(test_refresh_all_counts_every_valid_group);
	RUN_TEST(test_refresh_all_leaves_dirty_bits_pending);

	RUN_TEST(test_debug_entry_points_are_safe_to_call);

#if RENDER_ENGINE_DEBUG
	RUN_TEST(test_bind_records_name_and_screen);
	RUN_TEST(test_bind_records_null_name_as_null);
	RUN_TEST(test_bindings_are_attributed_to_their_own_screen);

	RUN_TEST(test_update_count_increments_only_on_change);
	RUN_TEST(test_stats_separate_examined_from_evaluated);
	RUN_TEST(test_reset_stats_clears_totals_and_per_binding_counts);

	RUN_TEST(test_overflow_is_counted);

	RUN_TEST(test_screen_name_lookup);
	RUN_TEST(test_unregistered_screen_reports_question_mark);
	RUN_TEST(test_long_screen_name_is_truncated);
	RUN_TEST(test_screen_registry_overflow_is_ignored);

	RUN_TEST(test_reset_bindings_clears_the_screen_registry);
	RUN_TEST(test_reset_bindings_clears_the_dropped_counter);
	RUN_TEST(test_reset_bindings_keeps_cumulative_stats);
	RUN_TEST(test_screen_registry_survives_repeated_cycles);

	RUN_TEST(test_overlay_rehighlights_after_a_rebuild);
	RUN_TEST(test_overlay_reports_no_phantom_burst_after_a_rebuild);
	RUN_TEST(test_overlay_reset_touches_no_widget);

	RUN_TEST(test_dump_handles_empty_and_unnamed_bindings);
#else
	RUN_TEST(test_screen_name_is_always_unknown);
#endif

	return UNITY_END();
}
