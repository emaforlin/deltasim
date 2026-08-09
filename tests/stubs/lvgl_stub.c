/**
 * @file lvgl_stub.c
 * @brief Storage for the LVGL test stub's mutable state.
 *
 * Everything else in lvgl.h is a static inline no-op. The active screen is the
 * exception: the engine reads it and the test writes it, so the two need to
 * agree on one object rather than each getting a per-translation-unit copy.
 */

#include "lvgl.h"

lv_obj_t *lv_stub_active_screen = NULL;
