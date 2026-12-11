#include "preflight_pattern.h"

#include "preflight_report.h"

#define BAR_COUNT 8
#define BAR_W (PREFLIGHT_PANEL_W / BAR_COUNT)
#define OUTLINE 4
#define BOX_X 112
#define BOX_Y 168
#define BOX_W 800
#define BOX_H 264
#define DIGIT_X 144
#define DIGIT_Y 188
#define CELL 32
#define DIGIT_W (5 * CELL)
#define DIGIT_H (7 * CELL)
#define DIGIT_STEP (DIGIT_W + CELL)
#define WHITE 0xFFFF
#define BLACK 0x0000

static const uint16_t k_bars[BAR_COUNT] = {0xFFFF, 0xFFE0, 0x07FF, 0x07E0, 0xF81F, 0xF800, 0x001F, 0x0000};

/* One byte per row, bit 4 is the left column. */
static const uint8_t k_font[10][7] = {
	{0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},
	{0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}, {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E},
	{0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}, {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},
	{0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}, {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},
	{0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}, {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C},
};

static void fill_rect(uint16_t *fb, int x, int y, int w, int h, uint16_t color)
{
	for (int j = y; j < y + h; j++) {
		for (int i = x; i < x + w; i++) {
			fb[j * PREFLIGHT_PANEL_W + i] = color;
		}
	}
}

void preflight_pattern_draw(uint16_t *fb, uint16_t code)
{
	for (int b = 0; b < BAR_COUNT; b++) {
		fill_rect(fb, b * BAR_W, 0, BAR_W, PREFLIGHT_PANEL_H, k_bars[b]);
	}

	fill_rect(fb, 0, 0, PREFLIGHT_PANEL_W, OUTLINE, WHITE);
	fill_rect(fb, 0, PREFLIGHT_PANEL_H - OUTLINE, PREFLIGHT_PANEL_W, OUTLINE, WHITE);
	fill_rect(fb, 0, 0, OUTLINE, PREFLIGHT_PANEL_H, WHITE);
	fill_rect(fb, PREFLIGHT_PANEL_W - OUTLINE, 0, OUTLINE, PREFLIGHT_PANEL_H, WHITE);

	fill_rect(fb, BOX_X, BOX_Y, BOX_W, BOX_H, BLACK);

	for (int d = 0; d < 4; d++) {
		static const unsigned div[4] = {1000, 100, 10, 1};
		const unsigned digit = (code / div[d]) % 10;

		for (int row = 0; row < 7; row++) {
			for (int col = 0; col < 5; col++) {
				if (k_font[digit][row] & (0x10 >> col)) {
					fill_rect(fb, DIGIT_X + d * DIGIT_STEP + col * CELL, DIGIT_Y + row * CELL, CELL, CELL, WHITE);
				}
			}
		}
	}
}
