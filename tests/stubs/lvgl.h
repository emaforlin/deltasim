/**
 * @file lvgl.h
 * @brief Minimal LVGL type stubs for host-side unit tests.
 *
 * Provides only the opaque types and structs referenced by skin_engine.h
 * so that headers compile without the full LVGL source tree.
 * No functional LVGL code is included — tests must not call LVGL APIs.
 */

#ifndef LVGL_STUB_H
#define LVGL_STUB_H

#include <stdint.h>
#include <stddef.h>

typedef struct { int _dummy; } lv_obj_t;

typedef struct { int _dummy; } lv_font_t;

typedef struct {
	uint8_t header[12];
	const uint8_t *data;
	uint32_t data_size;
} lv_image_dsc_t;

static inline void lv_binfont_destroy(lv_font_t *f) { (void)f; }

#endif /* LVGL_STUB_H */
