/**
 * @file test_led_strip.c
 * @brief Unit tests for the LVGL-free led_strip helpers (render_led_strip.h).
 *
 * Fill order, fill rank, band colors and the blink phase are plain functions
 * of their arguments, so they are tested here against render_engine_core with
 * no LVGL stub at all. What the render callback and render_engine_tick() do
 * with them is covered by test_led_strip_render.c.
 */

#include "render_led_strip.h"
#include "unity.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define MIN_VAL 1000.0f
#define MAX_VAL 8000.0f

static const led_strip_rgb_t GREEN = {0, 255, 0};
static const led_strip_rgb_t YELLOW = {255, 255, 0};
static const led_strip_rgb_t RED = {255, 0, 0};

/* 1000 green / 5000 yellow / 7000 red, the bands the issue's examples use. */
static const led_strip_band_t BANDS[] = {
	{1000.0f, {0, 255, 0}},
	{5000.0f, {255, 255, 0}},
	{7000.0f, {255, 0, 0}},
};
#define BAND_COUNT ((uint8_t)(sizeof(BANDS) / sizeof(BANDS[0])))

void setUp(void) {}
void tearDown(void) {}

/* Bit i set when LED i is lit at @p value: lit iff its fill rank is below the
 * number of steps lit, the contract the render callback relies on. */
static uint32_t lit_mask(float value, uint8_t led_count, led_strip_fill_t mode) {
	uint8_t steps = led_strip_steps_lit(value, MIN_VAL, MAX_VAL, led_count, mode);
	uint32_t mask = 0;
	for (uint8_t i = 0; i < led_count; i++) {
		if (led_strip_fill_rank(i, led_count, mode) < steps) {
			mask |= 1u << i;
		}
	}
	return mask;
}

#define BITS2(a, b) ((1u << (a)) | (1u << (b)))

static void assert_rgb(led_strip_rgb_t expected, led_strip_rgb_t actual, uint8_t index) {
	char msg[32];
	snprintf(msg, sizeof(msg), "LED %u", (unsigned)index);
	TEST_ASSERT_EQUAL_UINT8_MESSAGE(expected.r, actual.r, msg);
	TEST_ASSERT_EQUAL_UINT8_MESSAGE(expected.g, actual.g, msg);
	TEST_ASSERT_EQUAL_UINT8_MESSAGE(expected.b, actual.b, msg);
}

/* ── Outside-in fill (AC-2) ─────────────────────────────────────────────── */

void test_outside_in_is_the_zero_value(void) {
	/* A memset config, and a descriptor with no fill_mode, must fill outside-in. */
	TEST_ASSERT_EQUAL_INT(0, LED_STRIP_FILL_OUTSIDE_IN);
}

void test_outside_in_even_count_lights_pairs_from_the_ends(void) {
	TEST_ASSERT_EQUAL_HEX32(0, lit_mask(500.0f, 8, LED_STRIP_FILL_OUTSIDE_IN));
	TEST_ASSERT_EQUAL_HEX32(0, lit_mask(1000.0f, 8, LED_STRIP_FILL_OUTSIDE_IN));
	TEST_ASSERT_EQUAL_HEX32(0, lit_mask(2749.0f, 8, LED_STRIP_FILL_OUTSIDE_IN));
	TEST_ASSERT_EQUAL_HEX32(BITS2(0, 7), lit_mask(2750.0f, 8, LED_STRIP_FILL_OUTSIDE_IN));
	TEST_ASSERT_EQUAL_HEX32(BITS2(0, 7) | BITS2(1, 6), lit_mask(4500.0f, 8, LED_STRIP_FILL_OUTSIDE_IN));
	TEST_ASSERT_EQUAL_HEX32(BITS2(0, 7) | BITS2(1, 6) | BITS2(2, 5), lit_mask(6250.0f, 8, LED_STRIP_FILL_OUTSIDE_IN));
	TEST_ASSERT_EQUAL_HEX32(0xFF, lit_mask(8000.0f, 8, LED_STRIP_FILL_OUTSIDE_IN));
	TEST_ASSERT_EQUAL_HEX32(0xFF, lit_mask(9000.0f, 8, LED_STRIP_FILL_OUTSIDE_IN));
}

void test_outside_in_odd_count_lights_the_center_last(void) {
	TEST_ASSERT_EQUAL_HEX32(0, lit_mask(2749.0f, 7, LED_STRIP_FILL_OUTSIDE_IN));
	TEST_ASSERT_EQUAL_HEX32(BITS2(0, 6), lit_mask(2750.0f, 7, LED_STRIP_FILL_OUTSIDE_IN));
	TEST_ASSERT_EQUAL_HEX32(BITS2(0, 6) | BITS2(1, 5), lit_mask(4500.0f, 7, LED_STRIP_FILL_OUTSIDE_IN));
	TEST_ASSERT_EQUAL_HEX32(BITS2(0, 6) | BITS2(1, 5) | BITS2(2, 4), lit_mask(6250.0f, 7, LED_STRIP_FILL_OUTSIDE_IN));
	TEST_ASSERT_EQUAL_HEX32(BITS2(0, 6) | BITS2(1, 5) | BITS2(2, 4), lit_mask(7999.0f, 7, LED_STRIP_FILL_OUTSIDE_IN));
	TEST_ASSERT_EQUAL_HEX32(0x7F, lit_mask(8000.0f, 7, LED_STRIP_FILL_OUTSIDE_IN));
}

void test_outside_in_fill_rank_mirrors_around_the_center(void) {
	static const uint8_t even[8] = {0, 1, 2, 3, 3, 2, 1, 0};
	static const uint8_t odd[7] = {0, 1, 2, 3, 2, 1, 0};
	for (uint8_t i = 0; i < 8; i++) {
		TEST_ASSERT_EQUAL_UINT8(even[i], led_strip_fill_rank(i, 8, LED_STRIP_FILL_OUTSIDE_IN));
	}
	for (uint8_t i = 0; i < 7; i++) {
		TEST_ASSERT_EQUAL_UINT8(odd[i], led_strip_fill_rank(i, 7, LED_STRIP_FILL_OUTSIDE_IN));
	}
}

void test_outside_in_steps_count_pairs(void) {
	TEST_ASSERT_EQUAL_UINT8(4, led_strip_steps_lit(MAX_VAL, MIN_VAL, MAX_VAL, 8, LED_STRIP_FILL_OUTSIDE_IN));
	TEST_ASSERT_EQUAL_UINT8(4, led_strip_steps_lit(MAX_VAL, MIN_VAL, MAX_VAL, 7, LED_STRIP_FILL_OUTSIDE_IN));
	TEST_ASSERT_EQUAL_UINT8(1, led_strip_steps_lit(MAX_VAL, MIN_VAL, MAX_VAL, 1, LED_STRIP_FILL_OUTSIDE_IN));
	TEST_ASSERT_EQUAL_UINT8(0, led_strip_steps_lit(MAX_VAL, MIN_VAL, MAX_VAL, 0, LED_STRIP_FILL_OUTSIDE_IN));
}

/* The fill is a pure function of the value: no hysteresis, so a falling RPM
 * passes through exactly the lit sets a rising one did. */
void test_falling_sweep_matches_rising_sweep(void) {
	uint32_t rising[40];
	int n = 0;
	for (float v = 500.0f; v <= 9000.0f && n < 40; v += 250.0f) {
		rising[n++] = lit_mask(v, 8, LED_STRIP_FILL_OUTSIDE_IN);
	}
	int k = n;
	for (float v = 500.0f + 250.0f * (float)(n - 1); k > 0; v -= 250.0f) {
		k--;
		TEST_ASSERT_EQUAL_HEX32(rising[k], lit_mask(v, 8, LED_STRIP_FILL_OUTSIDE_IN));
	}
	/* And it is monotonic: going up never turns an LED off. */
	for (int i = 1; i < n; i++) {
		TEST_ASSERT_EQUAL_HEX32(rising[i - 1], rising[i] & rising[i - 1]);
	}
}

/* ── Left-to-right fill: today's formula (AC-2) ─────────────────────────── */

void test_left_to_right_keeps_todays_formula(void) {
	static const float values[] = {500, 1000, 1874, 1875, 4500, 6249, 7999, 8000, 9000};
	for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); i++) {
		int k = (int)(8.0f * (values[i] - MIN_VAL) / (MAX_VAL - MIN_VAL));
		k = k < 0 ? 0 : (k > 8 ? 8 : k);
		uint32_t expected = (k == 0) ? 0 : ((1u << k) - 1u);
		TEST_ASSERT_EQUAL_HEX32(expected, lit_mask(values[i], 8, LED_STRIP_FILL_LEFT_TO_RIGHT));
	}
}

void test_left_to_right_fill_rank_is_the_index(void) {
	for (uint8_t i = 0; i < 8; i++) {
		TEST_ASSERT_EQUAL_UINT8(i, led_strip_fill_rank(i, 8, LED_STRIP_FILL_LEFT_TO_RIGHT));
	}
}

/* ── Colors: band at fill rank, or the leds list (AC-3) ─────────────────── */

void test_outside_in_band_colors_follow_fill_rank(void) {
	led_strip_rgb_t out[LED_STRIP_MAX_LEDS];
	memset(out, 0xAA, sizeof(out));
	led_strip_resolve_colors(out, 8, LED_STRIP_FILL_OUTSIDE_IN, MIN_VAL, MAX_VAL, BANDS, BAND_COUNT, NULL, 0);

	/* Rank values 1875 / 3625 / 5375 / 7125: G G Y R R Y G G. */
	const led_strip_rgb_t expected[8] = {GREEN, GREEN, YELLOW, RED, RED, YELLOW, GREEN, GREEN};
	for (uint8_t i = 0; i < 8; i++) {
		assert_rgb(expected[i], out[i], i);
	}
}

void test_left_to_right_band_colors_follow_the_index(void) {
	led_strip_rgb_t out[LED_STRIP_MAX_LEDS];
	led_strip_resolve_colors(out, 8, LED_STRIP_FILL_LEFT_TO_RIGHT, MIN_VAL, MAX_VAL, BANDS, BAND_COUNT, NULL, 0);

	/* Rank values 1437.5 .. 7562.5: G G G G G Y Y R, as the callback colors today. */
	const led_strip_rgb_t expected[8] = {GREEN, GREEN, GREEN, GREEN, GREEN, YELLOW, YELLOW, RED};
	for (uint8_t i = 0; i < 8; i++) {
		assert_rgb(expected[i], out[i], i);
	}
}

void test_odd_center_takes_the_highest_band(void) {
	led_strip_rgb_t out[LED_STRIP_MAX_LEDS];
	led_strip_resolve_colors(out, 7, LED_STRIP_FILL_OUTSIDE_IN, MIN_VAL, MAX_VAL, BANDS, BAND_COUNT, NULL, 0);

	const led_strip_rgb_t expected[7] = {GREEN, GREEN, YELLOW, RED, YELLOW, GREEN, GREEN};
	for (uint8_t i = 0; i < 7; i++) {
		assert_rgb(expected[i], out[i], i);
	}
}

/* Below every threshold an LED takes the first band, as the callback does today. */
void test_rank_below_every_band_takes_the_first(void) {
	static const led_strip_band_t high[] = {{5000.0f, {255, 255, 0}}, {7000.0f, {255, 0, 0}}};
	led_strip_rgb_t out[LED_STRIP_MAX_LEDS];
	led_strip_resolve_colors(out, 8, LED_STRIP_FILL_OUTSIDE_IN, MIN_VAL, MAX_VAL, high, 2, NULL, 0);

	assert_rgb(YELLOW, out[0], 0); /* rank value 1875 */
	assert_rgb(YELLOW, out[1], 1); /* 3625 */
	assert_rgb(YELLOW, out[2], 2); /* 5375 */
	assert_rgb(RED, out[3], 3);	   /* 7125 */
}

void test_leds_list_wins_over_thresholds(void) {
	const led_strip_rgb_t leds[8] = {{1, 2, 3},	   {4, 5, 6},	 {7, 8, 9},	   {10, 11, 12},
									 {13, 14, 15}, {16, 17, 18}, {19, 20, 21}, {22, 23, 24}};
	led_strip_rgb_t out[LED_STRIP_MAX_LEDS];
	led_strip_resolve_colors(out, 8, LED_STRIP_FILL_OUTSIDE_IN, MIN_VAL, MAX_VAL, BANDS, BAND_COUNT, leds, 8);

	/* One entry per physical LED, whatever the fill order. */
	for (uint8_t i = 0; i < 8; i++) {
		assert_rgb(leds[i], out[i], i);
	}
}

void test_short_leds_list_repeats_its_last_entry(void) {
	const led_strip_rgb_t leds[2] = {{1, 2, 3}, {4, 5, 6}};
	led_strip_rgb_t out[LED_STRIP_MAX_LEDS];
	led_strip_resolve_colors(out, 5, LED_STRIP_FILL_LEFT_TO_RIGHT, MIN_VAL, MAX_VAL, BANDS, BAND_COUNT, leds, 2);

	assert_rgb(leds[0], out[0], 0);
	for (uint8_t i = 1; i < 5; i++) {
		assert_rgb(leds[1], out[i], i);
	}
}

void test_leds_list_without_thresholds(void) {
	const led_strip_rgb_t leds[1] = {{9, 8, 7}};
	led_strip_rgb_t out[LED_STRIP_MAX_LEDS];
	led_strip_resolve_colors(out, 4, LED_STRIP_FILL_OUTSIDE_IN, MIN_VAL, MAX_VAL, NULL, 0, leds, 1);

	for (uint8_t i = 0; i < 4; i++) {
		assert_rgb(leds[0], out[i], i);
	}
}

/* A count above the bound never writes past the output array. */
void test_resolve_clamps_led_count(void) {
	led_strip_rgb_t out[LED_STRIP_MAX_LEDS + 1];
	memset(out, 0xAA, sizeof(out));
	led_strip_resolve_colors(out, LED_STRIP_MAX_LEDS + 5, LED_STRIP_FILL_LEFT_TO_RIGHT, MIN_VAL, MAX_VAL, BANDS,
							 BAND_COUNT, NULL, 0);

	TEST_ASSERT_EQUAL_UINT8(0xAA, out[LED_STRIP_MAX_LEDS].r);
	TEST_ASSERT_EQUAL_UINT8(0xAA, out[LED_STRIP_MAX_LEDS].g);
	TEST_ASSERT_EQUAL_UINT8(0xAA, out[LED_STRIP_MAX_LEDS].b);
}

/* ── Blink phase (AC-4) ─────────────────────────────────────────────────── */

void test_blink_phase_is_on_then_off_and_repeats(void) {
	TEST_ASSERT_TRUE(led_strip_blink_on(0, 200, 225));
	TEST_ASSERT_TRUE(led_strip_blink_on(199, 200, 225));
	TEST_ASSERT_FALSE(led_strip_blink_on(200, 200, 225));
	TEST_ASSERT_FALSE(led_strip_blink_on(424, 200, 225));
	TEST_ASSERT_TRUE(led_strip_blink_on(425, 200, 225));
	TEST_ASSERT_TRUE(led_strip_blink_on(624, 200, 225));
	TEST_ASSERT_FALSE(led_strip_blink_on(625, 200, 225));
	TEST_ASSERT_TRUE(led_strip_blink_on(425u * 1000u, 200, 225));
}

/* lv_tick_get() wraps after ~49.7 days; the phase must stay defined there. */
void test_blink_phase_is_defined_at_the_tick_wrap(void) {
	uint32_t wrap = UINT32_MAX;
	TEST_ASSERT_EQUAL((wrap % 425u) < 200u, led_strip_blink_on(wrap, 200, 225));
}

int main(void) {
	UNITY_BEGIN();

	RUN_TEST(test_outside_in_is_the_zero_value);
	RUN_TEST(test_outside_in_even_count_lights_pairs_from_the_ends);
	RUN_TEST(test_outside_in_odd_count_lights_the_center_last);
	RUN_TEST(test_outside_in_fill_rank_mirrors_around_the_center);
	RUN_TEST(test_outside_in_steps_count_pairs);
	RUN_TEST(test_falling_sweep_matches_rising_sweep);

	RUN_TEST(test_left_to_right_keeps_todays_formula);
	RUN_TEST(test_left_to_right_fill_rank_is_the_index);

	RUN_TEST(test_outside_in_band_colors_follow_fill_rank);
	RUN_TEST(test_left_to_right_band_colors_follow_the_index);
	RUN_TEST(test_odd_center_takes_the_highest_band);
	RUN_TEST(test_rank_below_every_band_takes_the_first);
	RUN_TEST(test_leds_list_wins_over_thresholds);
	RUN_TEST(test_short_leds_list_repeats_its_last_entry);
	RUN_TEST(test_leds_list_without_thresholds);
	RUN_TEST(test_resolve_clamps_led_count);

	RUN_TEST(test_blink_phase_is_on_then_off_and_repeats);
	RUN_TEST(test_blink_phase_is_defined_at_the_tick_wrap);

	return UNITY_END();
}
