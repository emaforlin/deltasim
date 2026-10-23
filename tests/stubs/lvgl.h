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
	unsigned outline_writes; /**< Style writes the debug overlay made to it */
	int outline_opa;		 /**< Last outline opacity written                */
	struct { uint8_t r, g, b; } bg_color; /**< Last LV_PART_MAIN bg color written */
	unsigned bg_writes;		 /**< LV_PART_MAIN bg color writes made to it     */
} lv_obj_t;
typedef struct { int _dummy; } lv_font_t;
typedef struct { uint8_t r, g, b; } lv_color_t;
typedef struct lv_timer_t lv_timer_t;
typedef struct lv_event_t lv_event_t;
typedef void (*lv_timer_cb_t)(lv_timer_t *);
typedef void (*lv_event_cb_t)(lv_event_t *);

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
#define LV_OPA_TRANSP 0
#define LV_OPA_70 178
#define LV_SIZE_CONTENT 2001
#define LV_ALIGN_LEFT_MID 4
#define LV_DIR_VER 12
#define LV_EVENT_CLICKED 7
#define LV_LABEL_LONG_MODE_CLIP 1
#define LV_OBJ_FLAG_CLICKABLE (1UL << 1)
#define LV_OBJ_FLAG_HIDDEN (1UL << 0)
#define LV_SCROLLBAR_MODE_AUTO 3
#define LV_UNUSED(x) ((void)(x))

#define LV_MAX(a, b) ((a) > (b) ? (a) : (b))
#define LV_MIN(a, b) ((a) < (b) ? (a) : (b))

/* ── No-op stubs ───────────────────────────────────────────────────────── */

static inline lv_color_t lv_color_make(uint8_t r, uint8_t g, uint8_t b) {
	return (lv_color_t){r, g, b};
}

static inline void lv_binfont_destroy(lv_font_t *f) { (void)f; }
static inline void lv_label_set_text(lv_obj_t *o, const char *t) { (void)o; (void)t; }
static inline void lv_bar_set_value(lv_obj_t *o, int32_t v, int a) { (void)o; (void)v; (void)a; }
/* The main-part background is how a led_strip shows each LED, so writes to it
 * are recorded on the object: a test can assert the color an LED shows and how
 * many times it was restyled. NULL is tolerated, as the pool can run dry. */
static inline void lv_obj_set_style_bg_color(lv_obj_t *o, lv_color_t c, int p) {
	if (!o || p != LV_PART_MAIN) {
		return;
	}
	o->bg_color.r = c.r;
	o->bg_color.g = c.g;
	o->bg_color.b = c.b;
	o->bg_writes++;
}

static inline void lv_obj_set_user_data(lv_obj_t *o, void *d) { o->user_data = d; }
static inline void *lv_obj_get_user_data(lv_obj_t *o) { return o->user_data; }
static inline uint32_t lv_tick_get(void) { return 0; }

/* The idx-th object created with @p o as its parent, in creation order, or
 * NULL. Only pooled objects (lv_obj_create / lv_label_create) are children. */
lv_obj_t *lv_obj_get_child(lv_obj_t *o, int32_t idx);

/* Empty the object pool, for a test's setUp. Objects handed out before the
 * reset must not be used after it. */
void lv_stub_reset_pool(void);

/* Screen ownership: tests treat every object as its own screen unless they
 * set `parent` explicitly, so bindings can be attributed without a real tree. */
static inline lv_obj_t *lv_obj_get_screen(lv_obj_t *o) { return (o && o->parent) ? o->parent : o; }

/* ── Widget/style no-ops used by render_debug.c ─────────────────────────
 * The overlay is built out of ordinary LVGL widgets and styled with a long
 * list of setters. None of that is what the tests are about — they exercise
 * the bookkeeping around it (per-index state, sampling) — so every call here
 * is inert and only has to type-check.
 */

static inline lv_color_t lv_color_hex(uint32_t c) {
	return (lv_color_t){(uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c};
}
static inline lv_color_t lv_color_black(void) { return (lv_color_t){0, 0, 0}; }
static inline lv_color_t lv_color_white(void) { return (lv_color_t){255, 255, 255}; }
static inline int32_t lv_pct(int32_t x) { return x; }

lv_obj_t *lv_layer_top(void);
lv_obj_t *lv_obj_create(lv_obj_t *parent);
lv_obj_t *lv_label_create(lv_obj_t *parent);

static inline void lv_label_set_long_mode(lv_obj_t *o, int m) { (void)o; (void)m; }
static inline void lv_obj_set_width(lv_obj_t *o, int32_t w) { (void)o; (void)w; }
static inline void lv_obj_set_height(lv_obj_t *o, int32_t h) { (void)o; (void)h; }
static inline void lv_obj_align(lv_obj_t *o, int a, int32_t x, int32_t y) {
	(void)o; (void)a; (void)x; (void)y;
}
static inline void lv_obj_add_flag(lv_obj_t *o, uint32_t f) { (void)o; (void)f; }
static inline void lv_obj_remove_flag(lv_obj_t *o, uint32_t f) { (void)o; (void)f; }
static inline int lv_obj_has_flag(lv_obj_t *o, uint32_t f) { (void)o; (void)f; return 0; }
static inline void lv_obj_set_scrollbar_mode(lv_obj_t *o, int m) { (void)o; (void)m; }
static inline void lv_obj_set_scroll_dir(lv_obj_t *o, int d) { (void)o; (void)d; }
static inline void lv_obj_add_event_cb(lv_obj_t *o, lv_event_cb_t cb, int filter, void *ud) {
	(void)o; (void)cb; (void)filter; (void)ud;
}
static inline void lv_obj_set_style_bg_opa(lv_obj_t *o, int v, int p) { (void)o; (void)v; (void)p; }
static inline void lv_obj_set_style_border_color(lv_obj_t *o, lv_color_t c, int p) { (void)o; (void)c; (void)p; }
static inline void lv_obj_set_style_border_width(lv_obj_t *o, int32_t v, int p) { (void)o; (void)v; (void)p; }
static inline void lv_obj_set_style_max_height(lv_obj_t *o, int32_t v, int p) { (void)o; (void)v; (void)p; }
static inline void lv_obj_set_style_pad_all(lv_obj_t *o, int32_t v, int p) { (void)o; (void)v; (void)p; }
static inline void lv_obj_set_style_radius(lv_obj_t *o, int32_t v, int p) { (void)o; (void)v; (void)p; }
static inline void lv_obj_set_style_text_color(lv_obj_t *o, lv_color_t c, int p) { (void)o; (void)c; (void)p; }
static inline void lv_obj_set_style_text_font(lv_obj_t *o, const lv_font_t *f, int p) { (void)o; (void)f; (void)p; }

/* The outline channel is the one style the tests do care about: it is how the
 * overlay marks an active-screen binding, and set_highlight() must never touch
 * it on a torn-down widget. Writes are recorded on the object itself so a test
 * can assert what was, and was not, restyled. */
static inline void lv_obj_set_style_outline_color(lv_obj_t *o, lv_color_t c, int p) {
	(void)c; (void)p; o->outline_writes++;
}
static inline void lv_obj_set_style_outline_width(lv_obj_t *o, int32_t v, int p) {
	(void)v; (void)p; o->outline_writes++;
}
static inline void lv_obj_set_style_outline_pad(lv_obj_t *o, int32_t v, int p) {
	(void)v; (void)p; o->outline_writes++;
}
static inline void lv_obj_set_style_outline_opa(lv_obj_t *o, int v, int p) {
	(void)p; o->outline_writes++; o->outline_opa = v;
}

/* The overlay refreshes from an LVGL timer. Tests need to step that themselves,
 * so the stub keeps the registered callback instead of running a scheduler. */
extern lv_timer_cb_t lv_stub_timer_cb;
static inline lv_timer_t *lv_timer_create(lv_timer_cb_t cb, uint32_t period, void *ud) {
	(void)period; (void)ud;
	lv_stub_timer_cb = cb;
	return NULL;
}

/* Active screen. render_engine_update() skips bindings that do not sit on it,
 * so tests must be able to choose one. The storage lives in lvgl_stub.c: a
 * `static` here would give every translation unit its own copy, and the test
 * would be setting a different variable from the one the engine reads. */
extern lv_obj_t *lv_stub_active_screen;
static inline void lv_screen_load(lv_obj_t *scr) { lv_stub_active_screen = scr; }
static inline lv_obj_t *lv_screen_active(void) { return lv_stub_active_screen; }

#endif /* LVGL_STUB_H */
