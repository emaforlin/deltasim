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

#include "skin_engine.h"
#ifdef __cplusplus
extern "C" {
#endif

/* ── Capacity constants ────────────────────────────────────────────────── */

#define SKIN_MAX_WIDGETS_DESC 64
#define SKIN_MAX_SCREENS_DESC 4
#define SKIN_NAME_MAX 64

/* ── Color ─────────────────────────────────────────────────────────────── */

/** ARGB colour decoded from a "#AARRGGBB" hex string. */
typedef struct {
	uint8_t a; /**< Alpha: 0 = transparent, 255 = opaque */
	uint8_t r;
	uint8_t g;
	uint8_t b;
} skin_color_t;

/* ── Screen descriptor ─────────────────────────────────────────── */

typedef struct {
	char name[SKIN_NAME_MAX];
	skin_color_t bg_color;
	uint8_t widget_count;
} skin_screen_desc_t;

/* ── Top-level skin descriptor ─────────────────────────────────────────── */

typedef struct {
	uint8_t widget_count;
	uint8_t screen_count;
	uint16_t res_w;
	uint16_t res_h;
	uint32_t schema_version;
	char name[SKIN_NAME_MAX];
	skin_screen_desc_t screens[SKIN_MAX_SCREENS_DESC];
} skin_desc_t;

#ifdef __cplusplus
}
#endif

#endif