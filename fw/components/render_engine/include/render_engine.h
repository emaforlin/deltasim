#ifndef RENDER_ENGINE_H
#define RENDER_ENGINE_H

#include "telemetry_protocol.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RENDER_MAX_TEXT_LEN 16
#define RENDER_MAX_BINDINGS 64

typedef void *render_target_t;

typedef bool (*render_fmt_fn_t)(const void *data, const void *ctx, char *buf,
								size_t buf_len);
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

#define LED_STRIP_MAX_THRESHOLDS 8

typedef struct {
	uint8_t thresholds_count, led_count;
	float min_val, max_val;
	struct {
		uint8_t r, g, b;
	} color_off;
	struct {
		float value;
		uint8_t r, g, b;
	} thresholds[LED_STRIP_MAX_THRESHOLDS];
	struct {
		uint16_t on_ms, off_ms;
		float value;
		struct {
			uint8_t r, g, b;
		} color;
	} blink_above_config;
} led_strip_config_t;

void render_cb_led_strip(render_target_t target, const char *text);

/* internal functions */

typedef struct {
	render_target_t target;
	render_fmt_fn_t formatter;
	update_cb_t update_cb;
	const void *ctx;
	telemetry_packet_type_t packet_type;
	char cache[RENDER_MAX_TEXT_LEN];
} render_binding_t;

typedef struct {
	render_binding_t bindings[RENDER_MAX_BINDINGS];
	size_t count;
} render_engine_t;

void render_engine_init(render_engine_t *engine);

void render_engine_bind(render_engine_t *engine, render_target_t target,
						telemetry_packet_type_t packet_type,
						render_fmt_fn_t formatter, const void *ctx,
						update_cb_t update_cb);

void render_engine_update(render_engine_t *engine,
						  telemetry_packet_type_t packet_type,
						  const void *data);

/**
 * @brief Poll telemetry consumer for new data and push it into the engine.
 *
 * Checks has_new_dashboard() and has_new_timing(), copies snapshot data
 * via the thread-safe getters, and calls render_engine_update() for each
 * changed packet type. Designed to be called from the UI thread's main loop.
 *
 * @param engine  The render engine with registered bindings.
 * @return Number of packet types that were updated (0–3).
 */
int render_engine_poll_telemetry(render_engine_t *engine);

#endif /* RENDER_ENGINE_H */