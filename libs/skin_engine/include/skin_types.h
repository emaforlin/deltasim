/**
 * @file skin_types.h
 * @brief Internal descriptor types for the skin_engine component.
 *
 * These structs are plain C with no LVGL or ESP-IDF dependencies, so they
 * can be compiled on the host (simulation / unit-test build) as well as on
 * the target firmware.
 */

#ifndef SKIN_TYPES_H
#define SKIN_TYPES_H

#include "render_led_strip.h" /* LVGL-free: LED_STRIP_MAX_LEDS, fill mode, RGB */
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ── Capacity constants ────────────────────────────────────────────────── */

#define SKIN_MAX_PAGES_DESC 4
#define SKIN_MAX_WIDGETS_DESC 64
#define SKIN_ASSET_PATH_MAX 64
#define SKIN_BINDING_KEY_MAX 64
#define SKIN_FORMAT_KEY_MAX 32
#define SKIN_NAME_MAX 64

/* ── Enumerations ──────────────────────────────────────────────────────── */

typedef enum {
	SKIN_WIDGET_TYPE_LABEL = 0,
	SKIN_WIDGET_TYPE_RECT = 1,
	SKIN_WIDGET_TYPE_IMAGE = 2,
	SKIN_WIDGET_TYPE_BAR = 3,
	SKIN_WIDGET_TYPE_INDICATOR = 4,
	SKIN_WIDGET_TYPE_LED_STRIP = 5,
} skin_widget_type_t;

typedef enum {
	SKIN_ALIGN_LEFT = 0,
	SKIN_ALIGN_CENTER = 1,
	SKIN_ALIGN_RIGHT = 2,
} skin_align_t;

/* ── Color ─────────────────────────────────────────────────────────────── */

/** RGBA colour decoded from a "#RRGGBBAA" hex string. */
typedef struct {
	uint8_t r;
	uint8_t g;
	uint8_t b;
	uint8_t a; /**< Alpha: 0 = transparent, 255 = opaque */
} skin_color_t;

/* ── Widget descriptor ─────────────────────────────────────────── */

typedef struct {
	int16_t x, y;	 /**< Position in pixels (top-left corner) */
	int16_t w, h;	 /**< Size in pixels */
	uint8_t opacity; /**< Opacity: 0-255; 255 = opaque */

	skin_widget_type_t type;

	union {
		/** Fields specifics to type == SKIN_WIDGET_TYPE_LABEL */
		struct {
			char font_id[SKIN_ASSET_PATH_MAX]; /**< Relative path to .bin font */
			skin_color_t text_color;
			skin_align_t align;
			char binding[SKIN_BINDING_KEY_MAX];
			char format[SKIN_FORMAT_KEY_MAX];
			char static_text[SKIN_NAME_MAX]; /**< Text shown when no binding */
		} label;

		/** Fields specifics to type == SKIN_WIDGET_RECT */
		struct {
			skin_color_t bg_color;
			skin_color_t border_color;
			uint8_t border_width;
			uint8_t border_radius;
		} rect;

		/** Fields specifics to type == SKIN_WIDGET_TYPE_IMAGE */
		struct {
			char src[SKIN_ASSET_PATH_MAX]; /**< Relative path to .bin image */
		} image;

		/** Fields specifics to type == SKIN_WIDGET_TYPE_BAR */
		struct {
			char binding[SKIN_BINDING_KEY_MAX];
			float min_val, max_val;
			skin_color_t bg_color;
			uint8_t direction; /* 0 = horizontal, 1 = vertical */
			uint8_t threshold_count;
			struct {
				float value;
				skin_color_t color;
			} thresholds[8];
		} bar;

		/** Fields specifics to type == SKIN_WIDGET_TYPE_INDICATOR: a rect whose
		 * fill switches between color_off and color_on. */
		struct {
			char binding[64];
			uint8_t bit_mask;	/* >0: ON when (value & bit_mask) != 0 */
			float threshold_on; /* bit_mask==0: ON when value >= threshold_on */
			skin_color_t color_on, color_off;
			skin_color_t border_color;
			uint8_t border_width;
			uint8_t border_radius;
		} indicator;

		/** Fields specifics to type == SKIN_WIDGET_TYPE_LED_STRIP. The colors
		 * the new keys add are 3-byte RGB, which keeps this member no larger
		 * than label's, so the union does not grow. */
		struct {
			char binding[64];
			float min_val, max_val; /* min_val < max_val, checked by the parser */
			uint8_t led_count;		/* 0 when absent, else 1..LED_STRIP_MAX_LEDS */
			uint8_t gap;
			skin_color_t bg_color_off;
			uint8_t threshold_count;
			struct {
				float value;
				skin_color_t color;
			} thresholds[LED_STRIP_MAX_THRESHOLDS];
			led_strip_fill_t fill_mode;
			uint8_t leds_count; /* 0, or led_count: the list's last entry repeats */
			led_strip_rgb_t leds[LED_STRIP_MAX_LEDS];
			/** The "blink" object, or its defaults: max_val, 200/225 ms, no color. */
			struct {
				float blink_above;
				uint16_t on_ms, off_ms; /* on_ms == 0: never blinks ("blink": false) */
				bool has_color;			/* else the lit LEDs blink in their own color */
				led_strip_rgb_t color;
			} blink;
		} led_strip;
	};
} skin_widget_desc_t;

/* ── Page descriptor ─────────────────────────────────────────── */

typedef struct {
	char name[SKIN_NAME_MAX];
	skin_color_t bg_color;
	uint8_t widget_count;
	skin_widget_desc_t widgets[SKIN_MAX_WIDGETS_DESC];
} skin_page_desc_t;

/* ── Top-level skin descriptor ────────────────────────────────────*/

typedef struct {
	uint8_t widget_count;
	uint8_t page_count;
	uint16_t res_w;
	uint16_t res_h;
	uint32_t schema_version;
	char name[SKIN_NAME_MAX];
	skin_page_desc_t pages[SKIN_MAX_PAGES_DESC];
} skin_desc_t;

/* ── Loaded asset entry (host-safe) ───────────────────────────────────────
 *
 * This struct holds only the fields needed for pure-logic operations such as
 * deduplication (path lookup by string key) and type dispatch.  It contains
 * no LVGL or ESP-IDF types, so it can be compiled on the host for unit tests.
 *
 * Firmware builds extend the per-asset runtime data in skin_asset_runtime_t
 * (see skin_engine.h), keeping the two concerns separate.
 */

#define SKIN_ASSET_PATH_LEN 64

typedef enum {
	SKIN_ASSET_FONT = 1,
	SKIN_ASSET_IMAGE = 2,
} skin_asset_type_t;

typedef struct {
	char path[SKIN_ASSET_PATH_LEN]; /**< Relative path — dedup key */
	skin_asset_type_t type;
} skin_asset_t;

#ifdef __cplusplus
}
#endif

#endif