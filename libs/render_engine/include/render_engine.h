#ifndef RENDER_ENGINE_H
#define RENDER_ENGINE_H

#include "render_led_strip.h"
#include "telemetry_protocol.h"
#ifdef ESP_PLATFORM
/* CONFIG_RENDER_ENGINE_DEBUG lives here. Without it the flag below depends on
 * include order, and render_engine.c (which includes this header first) would
 * compile the debug code out while its callers expect it. */
#include "sdkconfig.h"
#endif
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RENDER_MAX_TEXT_LEN 16

/* Sized for the largest skin the parser accepts, so a valid skin never runs out:
 * 4 pages (SKIN_MAX_PAGES_DESC) of 64 widgets (SKIN_MAX_WIDGETS_DESC), and a
 * widget takes one binding at most. skin_builder.c fails the build if the skin
 * limits outgrow it. The firmware keeps the engine in a static (fw/main/main.c),
 * in internal RAM: about 36 bytes per binding, 48 under RENDER_ENGINE_DEBUG. */
#define RENDER_MAX_BINDINGS 256

/* ── Debug instrumentation flag ─────────────────────────────────────────
 * Off by default: the binding metadata, the update trace and the on-screen
 * overlay all compile out, so release builds pay no RAM or flash for them.
 *
 *   ESP-IDF : idf.py menuconfig → Component config → Render engine
 *   CMake   : cmake -DRENDER_ENGINE_DEBUG=ON  (make config DEBUG_RENDER=1)
 */
#if defined(CONFIG_RENDER_ENGINE_DEBUG) || defined(RENDER_ENGINE_DEBUG_FORCE)
#define RENDER_ENGINE_DEBUG 1
#else
#define RENDER_ENGINE_DEBUG 0
#endif

#define RENDER_MAX_NAME_LEN 32
#define RENDER_MAX_SCREENS 8

typedef void *render_target_t;

typedef bool (*render_fmt_fn_t)(const void *data, const void *ctx, char *buf, size_t buf_len);
typedef void (*update_cb_t)(render_target_t target, const char *new_text);

/* ── Built-in update callbacks ─────────────────────────────────────────── */

void render_cb_label(render_target_t target, const char *text);

#define BAR_MAX_THRESHOLDS 8

typedef struct {
	uint8_t count;
	struct {
		float value;
		uint8_t r, g, b;
	} entries[BAR_MAX_THRESHOLDS];
} bar_thresholds_t;

void render_cb_bar(render_target_t target, const char *text);

typedef struct {
	uint8_t bit_mask;
	float threshold_on;
	uint8_t on_r, on_g, on_b;
	uint8_t off_r, off_g, off_b;
	bool blink_when_on;
} indicator_config_t;

void render_cb_indicator(render_target_t target, const char *text);

/* Built by skin_builder, zero-filled first: zero runtime state means nothing
 * lit, every LED at color_off, which is how the builder creates them. */
typedef struct {
	uint8_t led_count; /**< Clamped to LED_STRIP_MAX_LEDS before indexing */
	led_strip_fill_t fill_mode;
	float min_val, max_val;
	led_strip_rgb_t color_off;
	led_strip_rgb_t colors[LED_STRIP_MAX_LEDS]; /**< Each LED's lit color, resolved once */
	struct {
		uint16_t on_ms, off_ms; /**< on_ms == 0: never blinks */
		float value;
	} blink_above_config;
	bool has_blink_color;
	led_strip_rgb_t blink_color; /**< Lit LEDs in the on phase; else their own color */

	/* Runtime state, owned by render_cb_led_strip() and render_engine_tick(). */
	float last_value;		  /**< Last value the binding delivered */
	bool blink_phase_on;	  /**< Phase the last tick computed */
	uint8_t applied_steps;	  /**< Steps shown lit; LED_STRIP_STEPS_UNKNOWN before the first value */
	bool applied_blink_color; /**< The lit LEDs show blink_color */
} led_strip_config_t;

/* Lights the LEDs for the value in @p text, writing only those whose shown
 * color changes. Reads no clock: the blink phase is the last tick's. */
void render_cb_led_strip(render_target_t target, const char *text);

/* internal functions */

typedef struct {
	render_target_t target;
	render_fmt_fn_t formatter;
	update_cb_t update_cb;
	const void *ctx;
	telemetry_packet_type_t packet_type;
	char cache[RENDER_MAX_TEXT_LEN];
#if RENDER_ENGINE_DEBUG
	const char *name;		/**< Skin binding key; static lifetime, may be NULL */
	render_target_t screen; /**< Owning LVGL screen, resolved at bind time   */
	uint32_t update_count;	/**< Times update_cb actually fired              */
#endif
} render_binding_t;

typedef struct {
	render_binding_t bindings[RENDER_MAX_BINDINGS];
	size_t count;
#if RENDER_ENGINE_DEBUG
	size_t dropped; /**< bind() calls rejected past RENDER_MAX_BINDINGS */
	struct {
		render_target_t obj;
		char name[RENDER_MAX_NAME_LEN];
	} screens[RENDER_MAX_SCREENS];
	uint8_t screen_count;
	bool trace; /**< Log every applied update; off by default */

	/* Cost of the binding pass, for judging optimizations. Cumulative since
	 * init() or the last reset; the overlay samples the deltas.
	 *
	 * scan and write are kept apart on purpose: they respond to different
	 * optimizations. Scan is the per-binding walk (filter, formatter, strcmp)
	 * and shrinks by evaluating fewer bindings; write is the update_cb, i.e.
	 * the LVGL calls and the invalidations they queue, and shrinks only by
	 * writing to fewer widgets. Lumping them hides which one a change moved. */
	struct {
		uint32_t calls;		  /**< render_engine_update() invocations           */
		uint32_t examined;	  /**< Bindings inspected (loop iterations)         */
		uint32_t evaluated;	  /**< Formatter invocations (passed the filters)   */
		uint32_t applied;	  /**< Cache misses, i.e. actual widget writes      */
		uint64_t scan_us;	  /**< Time in the pass, excluding update_cb        */
		uint64_t write_us;	  /**< Time inside update_cb                        */
		uint32_t max_call_us; /**< Slowest single update() call, scan + write   */
	} stats;
#endif
} render_engine_t;

void render_engine_init(render_engine_t *engine);

/**
 * @brief Register a binding between a telemetry field and a widget.
 *
 * @param name  Skin binding key (e.g. "powertrain.rpm"), used for debug
 *              output only.  Must have static lifetime; may be NULL.
 *              Ignored unless RENDER_ENGINE_DEBUG is enabled.
 */
void render_engine_bind(render_engine_t *engine, render_target_t target, telemetry_packet_type_t packet_type,
						render_fmt_fn_t formatter, const void *ctx, update_cb_t update_cb, const char *name);

void render_engine_update(render_engine_t *engine, telemetry_packet_type_t packet_type, const void *data);

/**
 * @brief Drop every binding, so a new skin can be built from a clean table.
 *
 * Must be called before the bound widgets are deleted: every binding holds a
 * raw @c lv_obj_t pointer that render_engine_update() dereferences on the very
 * first statement of its loop, and bind() appends, so a reload would otherwise
 * stack the new skin's bindings on top of the dead ones until
 * RENDER_MAX_BINDINGS is exhausted.
 *
 * Under RENDER_ENGINE_DEBUG this also clears the screen registry, the dropped
 * counter and the overlay's per-index state.  It never calls into LVGL — a
 * pure memset — so it is also safe on the load-failure rollback path, which
 * runs before LVGL is initialised.
 *
 * @c engine->stats is left untouched; use render_engine_reset_stats() for that.
 */
void render_engine_reset_bindings(render_engine_t *engine);

/**
 * @brief Poll telemetry consumer for new data and push it into the engine.
 *
 * Checks for dirty data, copies snapshot
 * via the thread-safe getters, and calls render_engine_update() for each
 * changed packet type. Designed to be called from the UI thread's main loop.
 *
 * @param engine  The render engine with registered bindings.
 * @return Number of packet types that were updated (0–5).
 */
int render_engine_poll_telemetry(render_engine_t *engine);

/**
 * @brief Push the latest value of every telemetry group, dirty or not.
 *
 * Call right after (re)building the bindings — a skin switch or reload. The
 * poll only forwards groups that changed since the previous poll, so without
 * this a freshly built widget stays at its static text until its group's next
 * packet; for rare groups such as session_id (track / car name) that can be
 * the rest of the session.
 *
 * Groups that have never received a packet are skipped. Does not consume the
 * dirty bits, so the next render_engine_poll_telemetry() behaves as usual.
 * Same threading rules as the poll: UI thread, LVGL lock held.
 *
 * @return Number of packet types that were pushed (0–5).
 */
int render_engine_refresh_all(render_engine_t *engine);

/**
 * @brief Advance the time-driven widgets to @p now_ms: the led_strip blink.
 *
 * Re-applies every led_strip on the active screen whose blink phase flipped,
 * from its last value, so a strip above its blink threshold keeps blinking
 * when no packet arrives. Strips that have no value yet are skipped. Call it
 * once per loop iteration right after render_engine_poll_telemetry(), with
 * lv_tick_get(); same threading rules as the poll.
 */
void render_engine_tick(render_engine_t *engine, uint32_t now_ms);

/* ── Debug instrumentation ──────────────────────────────────────────────
 * All of these are no-ops unless RENDER_ENGINE_DEBUG is enabled, so callers
 * never need to guard their call sites.
 */
#if RENDER_ENGINE_DEBUG

/**
 * @brief Give a screen object a human-readable name for debug output.
 *
 * The name is copied (truncated to RENDER_MAX_NAME_LEN - 1), because the
 * skin descriptor it comes from is freed once the UI has been built.
 */
void render_engine_register_screen(render_engine_t *engine, render_target_t screen, const char *name);

/** @brief Name of a registered screen, or "?" if it was never registered. */
const char *render_engine_screen_name(const render_engine_t *engine, render_target_t screen);

/** @brief Log one line per applied update (binding + owning screen). */
void render_engine_set_trace(render_engine_t *engine, bool enable);

/** @brief Log the binding table: key, owning screen, packet type, value. */
void render_engine_dump_bindings(const render_engine_t *engine);

/**
 * @brief Zero the cost counters (engine->stats).
 *
 * Call it once the dash has settled to drop startup transients, so a
 * before/after comparison is not skewed by the first frames.
 */
void render_engine_reset_stats(render_engine_t *engine);

#else /* !RENDER_ENGINE_DEBUG */

static inline void render_engine_register_screen(render_engine_t *engine, render_target_t screen, const char *name) {
	(void)engine;
	(void)screen;
	(void)name;
}

static inline const char *render_engine_screen_name(const render_engine_t *engine, render_target_t screen) {
	(void)engine;
	(void)screen;
	return "?";
}

static inline void render_engine_set_trace(render_engine_t *engine, bool enable) {
	(void)engine;
	(void)enable;
}

static inline void render_engine_dump_bindings(const render_engine_t *engine) { (void)engine; }

static inline void render_engine_reset_stats(render_engine_t *engine) { (void)engine; }

#endif /* RENDER_ENGINE_DEBUG */

#endif /* RENDER_ENGINE_H */