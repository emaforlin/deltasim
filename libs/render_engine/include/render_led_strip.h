/**
 * @file render_led_strip.h
 * @brief LVGL-free led_strip logic: fill order, fill rank, colors and blink phase.
 *
 * Plain functions of their arguments, built into render_engine_core, so the
 * skin parser, the builder and the host tests share them without LVGL.
 * render_cb_led_strip() and render_engine_tick() (render_engine.h) apply them
 * to the LED objects.
 */

#ifndef RENDER_LED_STRIP_H
#define RENDER_LED_STRIP_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LED_STRIP_MAX_LEDS 20		/* parser clamp, skin_types.h and led_strip_config_t */
#define LED_STRIP_MAX_THRESHOLDS 8	/* parser clamp and skin_types.h */
#define LED_STRIP_STEPS_UNKNOWN 0xFF /* led_strip_config_t.applied_steps before the first value */

/* Blink phases in ms: the defaults when a skin gives none, and the range the
 * parser accepts. The render loop ticks about every 30 ms on the board, so a
 * phase shorter than LED_STRIP_BLINK_MS_MIN could fall between two ticks. */
#define LED_STRIP_BLINK_ON_MS_DEFAULT 200
#define LED_STRIP_BLINK_OFF_MS_DEFAULT 225
#define LED_STRIP_BLINK_MS_MIN 50
#define LED_STRIP_BLINK_MS_MAX 5000

typedef enum { LED_STRIP_FILL_OUTSIDE_IN = 0, LED_STRIP_FILL_LEFT_TO_RIGHT } led_strip_fill_t;

typedef struct {
	uint8_t r, g, b;
} led_strip_rgb_t;

typedef struct {
	float value;
	led_strip_rgb_t color;
} led_strip_band_t;

/* Steps lit: 0 at or below min_val, all at max_val. A step is one LED (left_to_right)
 * or one outer pair, the center LED last for an odd count (outside_in). */
uint8_t led_strip_steps_lit(float value, float min_val, float max_val, uint8_t led_count, led_strip_fill_t mode);

uint8_t led_strip_fill_rank(uint8_t index, uint8_t led_count, led_strip_fill_t mode); /* lit iff rank < steps */

/* On for the first on_ms of every on_ms + off_ms period; always on for a zero period. */
bool led_strip_blink_on(uint32_t now_ms, uint16_t on_ms, uint16_t off_ms);

/* leds[] when leds_count > 0. Else an LED's band is the last threshold at or below
 * min_val + (max_val - min_val) * (rank + 0.5) / steps_total, with steps_total = led_count
 * for left_to_right (today's formula) and ceil(led_count / 2) for outside_in. */
void led_strip_resolve_colors(led_strip_rgb_t out[LED_STRIP_MAX_LEDS], uint8_t led_count, led_strip_fill_t mode,
							  float min_val, float max_val, const led_strip_band_t *bands, uint8_t band_count,
							  const led_strip_rgb_t *leds, uint8_t leds_count);

#ifdef __cplusplus
}
#endif

#endif /* RENDER_LED_STRIP_H */
