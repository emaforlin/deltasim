/**
 * @file lvgl_stub.c
 * @brief Storage and the few non-inline entry points of the LVGL test stub.
 *
 * Most of lvgl.h is a static inline no-op. What lives here is the state the
 * engine reads and the test writes, so the two agree on one object instead of
 * each translation unit getting its own copy:
 *
 *   - the active screen,
 *   - the timer callback the debug overlay registers,
 *   - a small pool the widget constructors hand out of, so the overlay and a
 *     led_strip's LEDs can be created without a real LVGL object tree.
 */

#include "lvgl.h"

lv_obj_t *lv_stub_active_screen = NULL;
lv_timer_cb_t lv_stub_timer_cb = NULL;

/* The overlay creates a panel and one label; a led_strip test creates up to
 * LED_STRIP_MAX_LEDS LEDs per strip, a few strips at a time. A fixed pool is
 * enough and keeps the stub allocation-free; objects are never deleted, only
 * dropped all at once by lv_stub_reset_pool(). */
#define STUB_OBJ_POOL 64
static lv_obj_t s_pool[STUB_OBJ_POOL];
static size_t s_pool_used;

static lv_obj_t *pool_take(lv_obj_t *parent) {
	if (s_pool_used >= STUB_OBJ_POOL) {
		return NULL;
	}
	lv_obj_t *o = &s_pool[s_pool_used++];
	*o = (lv_obj_t){0};
	o->parent = parent;
	return o;
}

static lv_obj_t s_layer_top;

lv_obj_t *lv_layer_top(void) { return &s_layer_top; }
lv_obj_t *lv_obj_create(lv_obj_t *parent) { return pool_take(parent); }
lv_obj_t *lv_label_create(lv_obj_t *parent) { return pool_take(parent); }

lv_obj_t *lv_obj_get_child(lv_obj_t *o, int32_t idx) {
	if (!o || idx < 0) {
		return NULL;
	}
	for (size_t i = 0; i < s_pool_used; i++) {
		if (s_pool[i].parent == o && idx-- == 0) {
			return &s_pool[i];
		}
	}
	return NULL;
}

void lv_stub_reset_pool(void) { s_pool_used = 0; }
