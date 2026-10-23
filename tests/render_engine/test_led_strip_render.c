/**
 * @file test_led_strip_render.c
 * @brief Unit tests for the led_strip render path: render_cb_led_strip() and
 *        render_engine_tick(), against the LVGL stub.
 *
 * Compiled twice, like test_render_bindings.c (see tests/CMakeLists.txt):
 *
 *   test_led_strip_render          — CONFIG_RENDER_ENGINE_DEBUG=1
 *   test_led_strip_render_release  — flag off, the shipping configuration
 *
 * Each strip is built the way skin_builder does it: a strip object on a
 * screen, one child per LED created at bg_color_off, a led_strip_config_t in
 * its user data with the colors resolved once, and a binding to the strip.
 * The stub records every main-part background write on the LED object, so a
 * test sees both the color an LED shows and how often it was restyled.
 *
 * The clock is the test's: render_engine_tick() takes now_ms, and the
 * callback never reads a clock of its own. Phases are asserted only after a
 * tick has set them.
 */

#include "lvgl.h" /* test stub — screen ownership, children, recorded bg color */
#include "render_engine.h"
#include "render_formatters.h"
#include "render_led_strip.h"
#include "telemetry_protocol.h"
#include "unity.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define MIN_VAL 1000.0f
#define MAX_VAL 8000.0f
#define NO_BLINK 9000.0f /* above max_val: the strip never blinks */

/* A multiple of the 425 ms blink period: on phase over [T0, T0 + 200). */
#define T0 (425u * 100u)
#define ON_MS 200u
#define PERIOD_MS 425u

static const led_strip_rgb_t OFF = {0x22, 0x22, 0x22};
static const led_strip_rgb_t GREEN = {0, 255, 0};
static const led_strip_rgb_t YELLOW = {255, 255, 0};
static const led_strip_rgb_t RED = {255, 0, 0};
static const led_strip_rgb_t BLINK = {10, 20, 30};

static const led_strip_band_t BANDS[] = {
	{1000.0f, {0, 255, 0}},
	{5000.0f, {255, 255, 0}},
	{7000.0f, {255, 0, 0}},
};
#define BAND_COUNT ((uint8_t)(sizeof(BANDS) / sizeof(BANDS[0])))

/* 8 LEDs, outside-in, three steps lit (4500..6249 rpm): all but the center pair. */
#define MASK8_3_STEPS 0xE7u
#define MASK8_2_STEPS 0xC3u

static render_engine_t engine;

static lv_obj_t screen_a;
static lv_obj_t screen_b;
static lv_obj_t strip_rpm;
static lv_obj_t strip_speed;
static led_strip_config_t cfg_rpm;
static led_strip_config_t cfg_speed;

void setUp(void) {
	render_engine_init(&engine);
	lv_stub_reset_pool();

	memset(&screen_a, 0, sizeof(screen_a));
	memset(&screen_b, 0, sizeof(screen_b));
	memset(&strip_rpm, 0, sizeof(strip_rpm));
	memset(&strip_speed, 0, sizeof(strip_speed));
	memset(&cfg_rpm, 0, sizeof(cfg_rpm));
	memset(&cfg_speed, 0, sizeof(cfg_speed));

	lv_screen_load(&screen_a);
}

void tearDown(void) { lv_screen_load(NULL); }

/* ── Fixture ────────────────────────────────────────────────────────────── */

/* The strip as skin_builder leaves it: LEDs at bg_color_off, nothing written
 * yet, colors resolved from the bands (or @p leds), blink at 200/225 ms when
 * @p blink_above is set. */
static void make_strip(lv_obj_t *strip, lv_obj_t *screen, led_strip_config_t *cfg, uint8_t led_count,
					   led_strip_fill_t mode, float blink_above, const led_strip_rgb_t *leds, uint8_t leds_count) {
	strip->parent = screen;
	for (uint8_t i = 0; i < led_count; i++) {
		lv_obj_t *led = lv_obj_create(strip);
		TEST_ASSERT_NOT_NULL_MESSAGE(led, "stub object pool exhausted");
		led->bg_color.r = OFF.r;
		led->bg_color.g = OFF.g;
		led->bg_color.b = OFF.b;
	}

	cfg->led_count = led_count;
	cfg->min_val = MIN_VAL;
	cfg->max_val = MAX_VAL;
	cfg->color_off.r = OFF.r;
	cfg->color_off.g = OFF.g;
	cfg->color_off.b = OFF.b;
	cfg->fill_mode = mode;
	led_strip_resolve_colors(cfg->colors, led_count, mode, MIN_VAL, MAX_VAL, BANDS, BAND_COUNT, leds, leds_count);
	if (blink_above > 0.0f) {
		cfg->blink_above_config.value = blink_above;
		cfg->blink_above_config.on_ms = 200;
		cfg->blink_above_config.off_ms = 225;
	}
	lv_obj_set_user_data(strip, cfg);
}

static void bind_strip(lv_obj_t *strip, const char *key) {
	const render_binding_entry_t *entry = render_binding_lookup(key);
	TEST_ASSERT_NOT_NULL_MESSAGE(entry, key);
	render_engine_bind(&engine, (render_target_t)strip, entry->packet_type, entry->formatter,
					   (const void *)(size_t)entry->field_offset, render_cb_led_strip, entry->key);
}

/* The common case: an 8-LED rpm strip on screen_a. */
static void make_rpm_strip(uint8_t led_count, led_strip_fill_t mode, float blink_above) {
	make_strip(&strip_rpm, &screen_a, &cfg_rpm, led_count, mode, blink_above, NULL, 0);
	bind_strip(&strip_rpm, "powertrain.rpm");
}

static void push(uint16_t rpm, float speed_kph) {
	telemetry_powertrain_t pt;
	memset(&pt, 0, sizeof(pt));
	pt.rpm = rpm;
	pt.speed = speed_kph;
	render_engine_update(&engine, TELEM_PKT_POWERTRAIN, &pt);
}

static void push_rpm(uint16_t rpm) { push(rpm, 0.0f); }

static void tick(uint32_t now_ms) { render_engine_tick(&engine, now_ms); }

static lv_obj_t *led(lv_obj_t *strip, int i) {
	lv_obj_t *o = lv_obj_get_child(strip, i);
	TEST_ASSERT_NOT_NULL(o);
	return o;
}

static unsigned writes(lv_obj_t *strip) {
	unsigned n = 0;
	for (int i = 0;; i++) {
		lv_obj_t *o = lv_obj_get_child(strip, i);
		if (!o) {
			return n;
		}
		n += o->bg_writes;
	}
}

static void clear_writes(lv_obj_t *strip) {
	for (int i = 0;; i++) {
		lv_obj_t *o = lv_obj_get_child(strip, i);
		if (!o) {
			return;
		}
		o->bg_writes = 0;
	}
}

static void assert_led(lv_obj_t *strip, int i, led_strip_rgb_t expected) {
	char msg[32];
	snprintf(msg, sizeof(msg), "LED %d", i);
	const lv_obj_t *o = led(strip, i);
	TEST_ASSERT_EQUAL_UINT8_MESSAGE(expected.r, o->bg_color.r, msg);
	TEST_ASSERT_EQUAL_UINT8_MESSAGE(expected.g, o->bg_color.g, msg);
	TEST_ASSERT_EQUAL_UINT8_MESSAGE(expected.b, o->bg_color.b, msg);
}

/* LEDs in @p lit_mask show @p lit (or their own resolved color when @p lit is
 * NULL); every other LED shows bg_color_off. */
static void assert_shown(lv_obj_t *strip, const led_strip_config_t *cfg, uint8_t led_count, uint32_t lit_mask,
						 const led_strip_rgb_t *lit) {
	for (uint8_t i = 0; i < led_count; i++) {
		if (lit_mask & (1u << i)) {
			assert_led(strip, i, lit ? *lit : cfg->colors[i]);
		} else {
			assert_led(strip, i, OFF);
		}
	}
}

/* ── Bindings and colors (AC-3) ─────────────────────────────────────────── */

void test_each_strip_follows_only_its_own_binding(void) {
	make_rpm_strip(8, LED_STRIP_FILL_OUTSIDE_IN, NO_BLINK);
	make_strip(&strip_speed, &screen_a, &cfg_speed, 8, LED_STRIP_FILL_LEFT_TO_RIGHT, NO_BLINK, NULL, 0);
	bind_strip(&strip_speed, "powertrain.speed_kph");

	push(5000, 2000.0f);
	clear_writes(&strip_rpm);
	clear_writes(&strip_speed);

	push(5000, 4000.0f); /* speed only */
	TEST_ASSERT_EQUAL_UINT(0, writes(&strip_rpm));
	TEST_ASSERT_GREATER_THAN_UINT(0, writes(&strip_speed));

	clear_writes(&strip_speed);
	push(7000, 4000.0f); /* rpm only */
	TEST_ASSERT_EQUAL_UINT(0, writes(&strip_speed));
	TEST_ASSERT_GREATER_THAN_UINT(0, writes(&strip_rpm));
}

/* The issue's fixed case: 8 LEDs over 1000..8000, 1000 G / 5000 Y / 7000 R,
 * no leds list, no blink, value 8000. */
void test_full_scale_band_colors_by_fill_rank(void) {
	make_rpm_strip(8, LED_STRIP_FILL_OUTSIDE_IN, NO_BLINK);
	make_strip(&strip_speed, &screen_a, &cfg_speed, 8, LED_STRIP_FILL_LEFT_TO_RIGHT, NO_BLINK, NULL, 0);
	bind_strip(&strip_speed, "powertrain.speed_kph");

	push(8000, 8000.0f);

	const led_strip_rgb_t outside_in[8] = {GREEN, GREEN, YELLOW, RED, RED, YELLOW, GREEN, GREEN};
	const led_strip_rgb_t left_to_right[8] = {GREEN, GREEN, GREEN, GREEN, GREEN, YELLOW, YELLOW, RED};
	for (int i = 0; i < 8; i++) {
		assert_led(&strip_rpm, i, outside_in[i]);
		assert_led(&strip_speed, i, left_to_right[i]);
	}
}

void test_unlit_leds_show_bg_color_off(void) {
	make_rpm_strip(8, LED_STRIP_FILL_OUTSIDE_IN, NO_BLINK);

	push_rpm(8000);
	push_rpm(4500); /* the center four go dark again */

	assert_shown(&strip_rpm, &cfg_rpm, 8, MASK8_2_STEPS, NULL);
	assert_led(&strip_rpm, 0, GREEN);
	assert_led(&strip_rpm, 7, GREEN);
}

void test_leds_list_colors_each_led(void) {
	const led_strip_rgb_t leds[8] = {{1, 2, 3}, {4, 5, 6}, {7, 8, 9}, {10, 11, 12},
									 {13, 14, 15}, {16, 17, 18}, {19, 20, 21}, {22, 23, 24}};
	make_strip(&strip_rpm, &screen_a, &cfg_rpm, 8, LED_STRIP_FILL_OUTSIDE_IN, NO_BLINK, leds, 8);
	bind_strip(&strip_rpm, "powertrain.rpm");

	push_rpm(8000);

	for (int i = 0; i < 8; i++) {
		assert_led(&strip_rpm, i, leds[i]);
	}
}

void test_blink_color_shows_on_lit_leds_in_the_on_phase(void) {
	make_rpm_strip(8, LED_STRIP_FILL_OUTSIDE_IN, 7000.0f);
	cfg_rpm.has_blink_color = true;
	cfg_rpm.blink_color = BLINK;

	push_rpm(7500);

	tick(T0);
	assert_shown(&strip_rpm, &cfg_rpm, 8, MASK8_3_STEPS, &BLINK);
	tick(T0 + ON_MS);
	assert_shown(&strip_rpm, &cfg_rpm, 8, 0, NULL);
	tick(T0 + PERIOD_MS);
	assert_shown(&strip_rpm, &cfg_rpm, 8, MASK8_3_STEPS, &BLINK);
}

/* ── Blink driven by the tick (AC-4) ────────────────────────────────────── */

void test_below_the_threshold_nothing_blinks(void) {
	make_rpm_strip(8, LED_STRIP_FILL_OUTSIDE_IN, 7000.0f);
	push_rpm(6999);
	tick(0);
	clear_writes(&strip_rpm);

	for (uint32_t now = 0; now <= 1000; now += 25) {
		tick(now);
	}

	TEST_ASSERT_EQUAL_UINT(0, writes(&strip_rpm));
	assert_shown(&strip_rpm, &cfg_rpm, 8, MASK8_3_STEPS, NULL);
}

void test_at_the_threshold_lit_leds_blink_200_on_225_off(void) {
	make_rpm_strip(8, LED_STRIP_FILL_OUTSIDE_IN, 7000.0f);
	push_rpm(7000);
	tick(T0);
	clear_writes(&strip_rpm);

	for (uint32_t cycle = 0; cycle < 3; cycle++) {
		uint32_t start = T0 + cycle * PERIOD_MS;
		tick(start);
		assert_shown(&strip_rpm, &cfg_rpm, 8, MASK8_3_STEPS, NULL);
		tick(start + ON_MS - 1);
		assert_shown(&strip_rpm, &cfg_rpm, 8, MASK8_3_STEPS, NULL);
		tick(start + ON_MS);
		assert_shown(&strip_rpm, &cfg_rpm, 8, 0, NULL);
		tick(start + PERIOD_MS - 1);
		assert_shown(&strip_rpm, &cfg_rpm, 8, 0, NULL);
	}

	/* Only the lit LEDs blink: the center pair was never touched. */
	TEST_ASSERT_EQUAL_UINT(0, led(&strip_rpm, 3)->bg_writes);
	TEST_ASSERT_EQUAL_UINT(0, led(&strip_rpm, 4)->bg_writes);
}

void test_falling_below_the_threshold_restores_the_steady_fill(void) {
	make_rpm_strip(8, LED_STRIP_FILL_OUTSIDE_IN, 7000.0f);
	push_rpm(7000);
	tick(T0);
	tick(T0 + ON_MS); /* off phase: every LED dark */
	assert_shown(&strip_rpm, &cfg_rpm, 8, 0, NULL);

	push_rpm(6999); /* the update itself brings the fill back, no tick needed */
	assert_shown(&strip_rpm, &cfg_rpm, 8, MASK8_3_STEPS, NULL);

	clear_writes(&strip_rpm);
	tick(T0 + PERIOD_MS);
	tick(T0 + PERIOD_MS + ON_MS);
	TEST_ASSERT_EQUAL_UINT(0, writes(&strip_rpm));
}

/* The parser defaults blink_above to max_val: such a strip blinks only once full. */
void test_blink_at_max_val_only_when_full(void) {
	make_rpm_strip(8, LED_STRIP_FILL_OUTSIDE_IN, MAX_VAL);

	push_rpm(7999);
	tick(T0);
	tick(T0 + ON_MS);
	assert_shown(&strip_rpm, &cfg_rpm, 8, MASK8_3_STEPS, NULL);

	push_rpm(8000);
	tick(T0 + PERIOD_MS);
	assert_shown(&strip_rpm, &cfg_rpm, 8, 0xFFu, NULL);
	tick(T0 + PERIOD_MS + ON_MS);
	assert_shown(&strip_rpm, &cfg_rpm, 8, 0, NULL);
}

/* ── Only the LEDs that change are written (AC-5) ───────────────────────── */

void test_unchanged_snapshot_writes_nothing(void) {
	make_rpm_strip(8, LED_STRIP_FILL_OUTSIDE_IN, NO_BLINK);
	push_rpm(5000);
	clear_writes(&strip_rpm);

	for (int i = 0; i < 100; i++) {
		push_rpm(5000);
	}

	TEST_ASSERT_EQUAL_UINT(0, writes(&strip_rpm));
}

void test_new_values_with_the_same_lit_set_write_nothing(void) {
	make_rpm_strip(8, LED_STRIP_FILL_OUTSIDE_IN, NO_BLINK);
	push_rpm(5000);
	clear_writes(&strip_rpm);

	/* 4500..6183: every one a new text, so the callback runs, but two steps
	 * stay lit throughout. */
	for (int i = 0; i < 100; i++) {
		push_rpm((uint16_t)(4500 + i * 17));
	}

	TEST_ASSERT_EQUAL_UINT(0, writes(&strip_rpm));
}

void test_one_more_lit_pair_writes_two_leds(void) {
	make_rpm_strip(8, LED_STRIP_FILL_OUTSIDE_IN, NO_BLINK);
	push_rpm(4500);
	clear_writes(&strip_rpm);

	push_rpm(6250);

	TEST_ASSERT_EQUAL_UINT(2, writes(&strip_rpm));
	TEST_ASSERT_EQUAL_UINT(1, led(&strip_rpm, 2)->bg_writes);
	TEST_ASSERT_EQUAL_UINT(1, led(&strip_rpm, 5)->bg_writes);
}

void test_odd_center_writes_one_led(void) {
	make_rpm_strip(7, LED_STRIP_FILL_OUTSIDE_IN, NO_BLINK);
	push_rpm(6250);
	clear_writes(&strip_rpm);

	push_rpm(8000);

	TEST_ASSERT_EQUAL_UINT(1, writes(&strip_rpm));
	TEST_ASSERT_EQUAL_UINT(1, led(&strip_rpm, 3)->bg_writes);
}

/* ── Between packets (AC-8) ─────────────────────────────────────────────── */

void test_ticks_below_the_threshold_write_nothing(void) {
	make_rpm_strip(8, LED_STRIP_FILL_OUTSIDE_IN, 7000.0f);
	push_rpm(5000);
	clear_writes(&strip_rpm);

	for (uint32_t i = 0; i < 50; i++) {
		tick(i * 37u);
	}

	TEST_ASSERT_EQUAL_UINT(0, writes(&strip_rpm));
}

/* Telemetry stops above the threshold: the last valid value keeps blinking. */
void test_last_value_above_the_threshold_keeps_blinking(void) {
	make_rpm_strip(8, LED_STRIP_FILL_OUTSIDE_IN, 7000.0f);
	push_rpm(7500);
	tick(T0);
	clear_writes(&strip_rpm);

	for (uint32_t cycle = 0; cycle < 4; cycle++) {
		tick(T0 + cycle * PERIOD_MS + ON_MS);
		assert_shown(&strip_rpm, &cfg_rpm, 8, 0, NULL);
		tick(T0 + (cycle + 1) * PERIOD_MS);
		assert_shown(&strip_rpm, &cfg_rpm, 8, MASK8_3_STEPS, NULL);
	}

	/* Six lit LEDs, two flips per cycle, four cycles. */
	TEST_ASSERT_EQUAL_UINT(6u * 2u * 4u, writes(&strip_rpm));
}

void test_tick_skips_strips_off_the_active_screen(void) {
	make_strip(&strip_rpm, &screen_b, &cfg_rpm, 8, LED_STRIP_FILL_OUTSIDE_IN, 7000.0f, NULL, 0);
	bind_strip(&strip_rpm, "powertrain.rpm");

	lv_screen_load(&screen_b);
	push_rpm(7500);
	tick(T0); /* on phase */
	lv_screen_load(&screen_a);
	clear_writes(&strip_rpm);

	for (uint32_t now = T0; now < T0 + 3u * PERIOD_MS; now += 25) {
		tick(now);
	}
	TEST_ASSERT_EQUAL_UINT(0, writes(&strip_rpm));

	/* Back on screen, in the off phase: it picks the blink up again. */
	lv_screen_load(&screen_b);
	tick(T0 + 3u * PERIOD_MS + ON_MS);
	TEST_ASSERT_GREATER_THAN_UINT(0, writes(&strip_rpm));
	assert_shown(&strip_rpm, &cfg_rpm, 8, 0, NULL);
}

void test_strip_without_a_value_ignores_ticks(void) {
	make_rpm_strip(8, LED_STRIP_FILL_OUTSIDE_IN, 7000.0f);

	for (uint32_t now = 0; now < 2000; now += 25) {
		tick(now);
	}

	TEST_ASSERT_EQUAL_UINT(0, writes(&strip_rpm));
}

void test_tick_on_an_empty_engine_is_safe(void) {
	tick(0);
	tick(T0);
	TEST_ASSERT_EQUAL_UINT(0, engine.count);
}

/* ── Bounds (AC-7) ──────────────────────────────────────────────────────── */

void test_led_count_above_the_bound_is_clamped(void) {
	make_rpm_strip(LED_STRIP_MAX_LEDS, LED_STRIP_FILL_OUTSIDE_IN, NO_BLINK);
	cfg_rpm.led_count = LED_STRIP_MAX_LEDS + 5;

	push_rpm(8000);

	for (int i = 0; i < LED_STRIP_MAX_LEDS; i++) {
		assert_led(&strip_rpm, i, cfg_rpm.colors[i]);
	}
}

int main(void) {
	UNITY_BEGIN();

	RUN_TEST(test_each_strip_follows_only_its_own_binding);
	RUN_TEST(test_full_scale_band_colors_by_fill_rank);
	RUN_TEST(test_unlit_leds_show_bg_color_off);
	RUN_TEST(test_leds_list_colors_each_led);
	RUN_TEST(test_blink_color_shows_on_lit_leds_in_the_on_phase);

	RUN_TEST(test_below_the_threshold_nothing_blinks);
	RUN_TEST(test_at_the_threshold_lit_leds_blink_200_on_225_off);
	RUN_TEST(test_falling_below_the_threshold_restores_the_steady_fill);
	RUN_TEST(test_blink_at_max_val_only_when_full);

	RUN_TEST(test_unchanged_snapshot_writes_nothing);
	RUN_TEST(test_new_values_with_the_same_lit_set_write_nothing);
	RUN_TEST(test_one_more_lit_pair_writes_two_leds);
	RUN_TEST(test_odd_center_writes_one_led);

	RUN_TEST(test_ticks_below_the_threshold_write_nothing);
	RUN_TEST(test_last_value_above_the_threshold_keeps_blinking);
	RUN_TEST(test_tick_skips_strips_off_the_active_screen);
	RUN_TEST(test_strip_without_a_value_ignores_ticks);
	RUN_TEST(test_tick_on_an_empty_engine_is_safe);

	RUN_TEST(test_led_count_above_the_bound_is_clamped);

	return UNITY_END();
}
