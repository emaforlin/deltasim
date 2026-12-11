/**
 * @file test_preflight_pattern.c
 * @brief The preflight image's test pattern (#166): bars, outline, code box and
 *        digits, drawn into a RAM framebuffer.
 */

#include "preflight_pattern.h"
#include "preflight_report.h"
#include "unity.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define W PREFLIGHT_PANEL_W
#define H PREFLIGHT_PANEL_H
#define GUARD W /* one row before and after */

void setUp(void) {}
void tearDown(void) {}

static const uint16_t k_bars[8] = {0xFFFF, 0xFFE0, 0x07FF, 0x07E0, 0xF81F, 0xF800, 0x001F, 0x0000};

static uint16_t *s_mem;
static uint16_t *s_fb;

static void draw(uint16_t code) {
	s_mem = malloc((size_t)(W * H + 2 * GUARD) * sizeof(uint16_t));
	TEST_ASSERT_NOT_NULL(s_mem);
	for (size_t i = 0; i < (size_t)(W * H + 2 * GUARD); i++) {
		s_mem[i] = 0xA5A5;
	}
	s_fb = s_mem + GUARD;
	preflight_pattern_draw(s_fb, code);
}

static void release(void) {
	free(s_mem);
	s_mem = NULL;
}

static uint16_t px(int x, int y) { return s_fb[y * W + x]; }

static void test_bar_colours_at_mid_height(void) {
	draw(1234);
	for (int b = 0; b < 8; b++) {
		TEST_ASSERT_EQUAL_HEX16(k_bars[b], px(b * 128 + 64, 80));
	}
	release();
}

static void test_outline_on_all_four_edges_and_bars_just_inside(void) {
	draw(1234);
	/* Blue bar, so a white edge cannot be mistaken for the bar's own colour. */
	const int x = 6 * 128 + 64;
	TEST_ASSERT_EQUAL_HEX16(0xFFFF, px(x, 0));
	TEST_ASSERT_EQUAL_HEX16(0xFFFF, px(x, 3));
	TEST_ASSERT_EQUAL_HEX16(0x001F, px(x, 4));
	TEST_ASSERT_EQUAL_HEX16(0x001F, px(x, H - 5));
	TEST_ASSERT_EQUAL_HEX16(0xFFFF, px(x, H - 4));
	TEST_ASSERT_EQUAL_HEX16(0xFFFF, px(x, H - 1));
	/* Left and right edges; the last bar is black, so its edge is told apart from it. */
	TEST_ASSERT_EQUAL_HEX16(0xFFFF, px(W - 1, 300));
	TEST_ASSERT_EQUAL_HEX16(0xFFFF, px(W - 4, 300));
	TEST_ASSERT_EQUAL_HEX16(0x0000, px(W - 5, 80));
	TEST_ASSERT_EQUAL_HEX16(0xFFFF, px(0, 300));
	TEST_ASSERT_EQUAL_HEX16(0xFFFF, px(3, 300));
	TEST_ASSERT_EQUAL_HEX16(0xFFFF, px(4, 80)); /* the first bar is white as well */
	TEST_ASSERT_EQUAL_HEX16(0xFFE0, px(128 + 4, 300 + 200)); /* second bar below the box */
	release();
}

static void test_box_corners(void) {
	draw(1234);
	TEST_ASSERT_EQUAL_HEX16(0x0000, px(112, 168));
	TEST_ASSERT_EQUAL_HEX16(0x0000, px(112 + 799, 168));
	TEST_ASSERT_EQUAL_HEX16(0x0000, px(112, 168 + 263));
	TEST_ASSERT_EQUAL_HEX16(0x0000, px(112 + 799, 168 + 263));
	/* One pixel outside each corner keeps the bar behind it. */
	TEST_ASSERT_EQUAL_HEX16(k_bars[0], px(111, 167));
	TEST_ASSERT_EQUAL_HEX16(k_bars[7], px(912, 432));
	TEST_ASSERT_EQUAL_HEX16(k_bars[0], px(111, 168 + 263 + 1));
	TEST_ASSERT_EQUAL_HEX16(k_bars[7], px(912, 167));
	release();
}

/* The digit cell grid: 1 where the cell is white, read from the centre of each cell. */
static void cells(int digit_index, uint8_t out[7]) {
	for (int row = 0; row < 7; row++) {
		out[row] = 0;
		for (int col = 0; col < 5; col++) {
			const int x = 144 + digit_index * 192 + col * 32 + 16;
			const int y = 188 + row * 32 + 16;
			if (px(x, y) == 0xFFFF) {
				out[row] |= (uint8_t)(0x10 >> col);
			}
		}
	}
}

static void test_ten_digits_are_all_different(void) {
	uint8_t grid[10][7];
	for (int d = 0; d < 10; d++) {
		draw((uint16_t)(d * 1111));
		cells(0, grid[d]);
		release();
	}
	for (int a = 0; a < 10; a++) {
		for (int b = a + 1; b < 10; b++) {
			TEST_ASSERT_TRUE_MESSAGE(memcmp(grid[a], grid[b], 7) != 0, "two digits look the same");
		}
	}
}

static void test_each_position_shows_its_own_digit(void) {
	static const uint16_t refs[4] = {1111, 2222, 3333, 4444};
	uint8_t ref[4][7];
	uint8_t got[7];

	for (int i = 0; i < 4; i++) {
		draw(refs[i]);
		cells(0, ref[i]);
		release();
	}
	draw(1234);
	for (int pos = 0; pos < 4; pos++) {
		cells(pos, got);
		TEST_ASSERT_EQUAL_UINT8_ARRAY(ref[pos], got, 7);
	}
	release();
}

static void test_digits_stay_inside_the_box(void) {
	draw(8888);
	/* Gap between digits and the box's margins are black. */
	TEST_ASSERT_EQUAL_HEX16(0x0000, px(144 - 1, 300));
	TEST_ASSERT_EQUAL_HEX16(0x0000, px(144 + 4 * 160 + 3 * 32 + 1, 300));
	TEST_ASSERT_EQUAL_HEX16(0x0000, px(144 + 160 + 10, 300));
	release();
}

static void test_the_buffer_is_not_overrun(void) {
	draw(9876);
	for (int i = 0; i < GUARD; i++) {
		TEST_ASSERT_EQUAL_HEX16(0xA5A5, s_mem[i]);
		TEST_ASSERT_EQUAL_HEX16(0xA5A5, s_mem[GUARD + W * H + i]);
	}
	release();
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_bar_colours_at_mid_height);
	RUN_TEST(test_outline_on_all_four_edges_and_bars_just_inside);
	RUN_TEST(test_box_corners);
	RUN_TEST(test_ten_digits_are_all_different);
	RUN_TEST(test_each_position_shows_its_own_digit);
	RUN_TEST(test_digits_stay_inside_the_box);
	RUN_TEST(test_the_buffer_is_not_overrun);
	return UNITY_END();
}
