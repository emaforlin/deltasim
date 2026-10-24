#include "render_led_strip.h"
#include <string.h>

static uint8_t clamp_count(uint8_t led_count) { return led_count > LED_STRIP_MAX_LEDS ? LED_STRIP_MAX_LEDS : led_count; }

/* One step per LED left to right; one per outer pair outside in, the center
 * of an odd count being a step of its own. */
static uint8_t steps_total(uint8_t led_count, led_strip_fill_t mode) {
	return mode == LED_STRIP_FILL_OUTSIDE_IN ? (uint8_t)((led_count + 1) / 2) : led_count;
}

uint8_t led_strip_steps_lit(float value, float min_val, float max_val, uint8_t led_count, led_strip_fill_t mode) {
	uint8_t total = steps_total(clamp_count(led_count), mode);
	if (total == 0) {
		return 0;
	}
	/* The parser rejects such a range; never divide by it. */
	if (!(max_val > min_val)) {
		return value >= max_val ? total : 0;
	}

	/* (value - min) * total first, as the callback always did: the float
	 * result then lands exactly on a step at its boundary value. Clamped
	 * before the cast, so NaN and far out-of-range values stay defined. */
	float x = (value - min_val) * (float)total / (max_val - min_val);
	if (!(x > 0.0f)) {
		return 0;
	}
	if (x >= (float)total) {
		return total;
	}
	return (uint8_t)x;
}

uint8_t led_strip_fill_rank(uint8_t index, uint8_t led_count, led_strip_fill_t mode) {
	if (index >= led_count) {
		return 0xFF;
	}
	if (mode == LED_STRIP_FILL_OUTSIDE_IN) {
		uint8_t mirror = (uint8_t)(led_count - 1 - index);
		return index < mirror ? index : mirror;
	}
	return index;
}

bool led_strip_blink_on(uint32_t now_ms, uint16_t on_ms, uint16_t off_ms) {
	uint32_t period = (uint32_t)on_ms + off_ms;
	if (period == 0) {
		return true;
	}
	return (now_ms % period) < on_ms;
}

void led_strip_resolve_colors(led_strip_rgb_t out[LED_STRIP_MAX_LEDS], uint8_t led_count, led_strip_fill_t mode,
							  float min_val, float max_val, const led_strip_band_t *bands, uint8_t band_count,
							  const led_strip_rgb_t *leds, uint8_t leds_count) {
	uint8_t n = clamp_count(led_count);

	if (leds && leds_count > 0) {
		for (uint8_t i = 0; i < n; i++) {
			out[i] = leds[i < leds_count ? i : leds_count - 1];
		}
		return;
	}

	if (!bands || band_count == 0) {
		memset(out, 0, n * sizeof(out[0]));
		return;
	}

	/* An LED takes the band of the value at the middle of its step, so both
	 * LEDs of an outside-in pair share a color. */
	uint8_t total = steps_total(n, mode);
	float range = max_val - min_val;
	for (uint8_t i = 0; i < n; i++) {
		float rank_val = min_val + range * ((float)led_strip_fill_rank(i, n, mode) + 0.5f) / (float)total;
		led_strip_rgb_t color = bands[0].color;
		for (uint8_t t = 0; t < band_count; t++) {
			if (rank_val >= bands[t].value) {
				color = bands[t].color;
			}
		}
		out[i] = color;
	}
}
