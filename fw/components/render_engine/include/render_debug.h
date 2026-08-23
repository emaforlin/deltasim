/**
 * @file render_debug.h
 * @brief On-screen debug overlay for the render engine.
 *
 * Two complementary views of what the render engine is updating:
 *
 *   - Bindings on the *active* screen are shown in place: a widget whose value
 *     changed since the last refresh gets a pink outline around itself.
 *   - Bindings on *inactive* screens — the ones no on-screen box could show —
 *     are listed in a panel on lv_layer_top() (so it survives lv_screen_load())
 *     with a (*) marker on the ones that changed, grouped per screen when the
 *     skin has more than two.
 *
 * render_debug_overlay_create() starts both.  The visibility calls below apply
 * to the panel only: the outlines keep tracking changes for as long as debug
 * mode is on, so the dash can be watched without the list covering it.
 *
 * All entry points are no-ops unless RENDER_ENGINE_DEBUG is enabled, so call
 * sites need no #ifdef.  Must be called from the UI thread — on firmware that
 * means while holding lvgl_port_lock(); the refresh itself runs in an LVGL
 * timer, i.e. in LVGL's own context, and needs no extra locking.
 */

#ifndef RENDER_DEBUG_H
#define RENDER_DEBUG_H

#include "render_engine.h"
#include <stdbool.h>

#if RENDER_ENGINE_DEBUG

/**
 * @brief Create the overlay and start its refresh timer.
 *
 * Idempotent: a second call only makes the existing panel visible.
 */
void render_debug_overlay_create(render_engine_t *engine);

/** @brief Show or hide the panel. The pink outlines are unaffected. */
void render_debug_overlay_set_visible(bool visible);

/** @brief Flip panel visibility. */
void render_debug_overlay_toggle(void);

/**
 * @brief Zero the cost counters and the peaks the panel shows.
 *
 * Also wired to a tap on the panel. Reset once the dash has settled before
 * timing anything: the peaks are sticky by design, so a startup burst would
 * otherwise dominate every later reading.
 */
void render_debug_overlay_reset_stats(void);

/**
 * @brief Drop the per-binding-index state the overlay carries across refreshes.
 *
 * Call it whenever the binding table is rebuilt (see
 * render_engine_reset_bindings(), which does it for you): index @c i then
 * refers to a different widget, so the stale entries would make the overlay
 * report a phantom first-sample burst and skip the outline on the new widget.
 *
 * A plain memset by design — it must never clear the outlines by restyling the
 * old targets, which are about to be, or already have been, deleted. The
 * outlines die with the widgets. The panel and its label live on
 * lv_layer_top() and are deliberately left alone: they survive skin teardown.
 */
void render_debug_overlay_reset(void);

#else /* !RENDER_ENGINE_DEBUG */

static inline void render_debug_overlay_create(render_engine_t *engine) { (void)engine; }
static inline void render_debug_overlay_set_visible(bool visible) { (void)visible; }
static inline void render_debug_overlay_toggle(void) {}
static inline void render_debug_overlay_reset_stats(void) {}
static inline void render_debug_overlay_reset(void) {}

#endif /* RENDER_ENGINE_DEBUG */

#endif /* RENDER_DEBUG_H */
