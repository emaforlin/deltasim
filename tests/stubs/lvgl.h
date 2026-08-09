/**
 * @file lvgl.h
 * @brief Minimal LVGL type stubs for host-side unit tests.
 *
 * Provides only the types and no-op functions referenced by render_engine.c
 * and skin_engine headers so they compile without the full LVGL source tree.
 * Tests must not rely on LVGL behavior — these are stubs only.
 */

#ifndef LVGL_STUB_H
#define LVGL_STUB_H

#include <stdint.h>
#include <stddef.h>

/* ── Types ─────────────────────────────────────────────────────────────── */

typedef struct lv_obj_t {
	void *user_data;
	struct lv_obj_t *parent; /**< NULL = the object is its own screen */
} lv_obj_t;
typedef struct { int _dummy; } lv_font_t;
typedef struct { uint8_t r, g, b; } lv_color_t;

typedef struct {
	uint8_t header[12];
	const uint8_t *data;
	uint32_t data_size;
} lv_image_dsc_t;

/* ── Constants ─────────────────────────────────────────────────────────── */

#define LV_PART_MAIN 0
#define LV_PART_INDICATOR 1
#define LV_ANIM_OFF 0
#define LV_OPA_COVER 255

#define LV_MAX(a, b) ((a) > (b) ? (a) : (b))
#define LV_MIN(a, b) ((a) < (b) ? (a) : (b))

/* ── No-op stubs ───────────────────────────────────────────────────────── */

static inline lv_color_t lv_color_make(uint8_t r, uint8_t g, uint8_t b) {
	return (lv_color_t){r, g, b};
}

static inline void lv_binfont_destroy(lv_font_t *f) { (void)f; }
static inline void lv_label_set_text(lv_obj_t *o, const char *t) { (void)o; (void)t; }
static inline void lv_bar_set_value(lv_obj_t *o, int32_t v, int a) { (void)o; (void)v; (void)a; }
static inline void lv_obj_set_style_bg_color(lv_obj_t *o, lv_color_t c, int p) { (void)o; (void)c; (void)p; }

static inline void lv_obj_set_user_data(lv_obj_t *o, void *d) { o->user_data = d; }
static inline void *lv_obj_get_user_data(lv_obj_t *o) { return o->user_data; }
static inline uint32_t lv_tick_get(void) { return 0; }
static inline lv_obj_t *lv_obj_get_child(lv_obj_t *o, int32_t idx) { (void)o; (void)idx; return NULL; }

/* Screen ownership: tests treat every object as its own screen unless they
 * set `parent` explicitly, so bindings can be attributed without a real tree. */
static inline lv_obj_t *lv_obj_get_screen(lv_obj_t *o) { return (o && o->parent) ? o->parent : o; }

/* Active screen. render_engine_update() skips bindings that do not sit on it,
 * so tests must be able to choose one. The storage lives in lvgl_stub.c: a
 * `static` here would give every translation unit its own copy, and the test
 * would be setting a different variable from the one the engine reads. */
extern lv_obj_t *lv_stub_active_screen;
static inline void lv_screen_load(lv_obj_t *scr) { lv_stub_active_screen = scr; }
static inline lv_obj_t *lv_screen_active(void) { return lv_stub_active_screen; }

#endif /* LVGL_STUB_H */
