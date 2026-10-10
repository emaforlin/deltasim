#include "render_engine.h"
#include "lvgl.h"
#include "render_debug.h"
#include "telemetry_consumer.h"
#include "telemetry_protocol.h"
#include <stdlib.h>
#include <string.h>

#if RENDER_ENGINE_DEBUG
#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "esp_timer.h"
#else
#include "esp_compat.h"
#endif

static const char *TAG = "render_engine";
#endif

void render_engine_init(render_engine_t *engine) { memset(engine, 0, sizeof(*engine)); }

void render_engine_bind(render_engine_t *engine, render_target_t target, telemetry_packet_type_t packet_type,
						render_fmt_fn_t formatter, const void *ctx, update_cb_t update_cb, const char *name) {
	render_binding_t b = {.target = target,
						  .formatter = formatter,
						  .update_cb = update_cb,
						  .ctx = ctx,
						  .packet_type = packet_type,
						  .cache = {0}};

#if RENDER_ENGINE_DEBUG
	b.name = name;
	/* The widget is already parented to its screen by the time it is bound,
	 * so resolve the owner once here instead of walking the tree per update. */
	b.screen = target ? (render_target_t)lv_obj_get_screen((lv_obj_t *)target) : NULL;
	b.update_count = 0;
#else
	(void)name;
#endif

	if (engine->count < RENDER_MAX_BINDINGS) {
		engine->bindings[engine->count] = b;
		engine->count++;
	} else {
#if RENDER_ENGINE_DEBUG
		engine->dropped++;
		ESP_LOGW(TAG, "Binding table full (%d) — dropped '%s'", RENDER_MAX_BINDINGS, name ? name : "?");
#endif
	}
}

void render_engine_update(render_engine_t *engine, telemetry_packet_type_t packet_type, const void *data) {

	char tmp[RENDER_MAX_TEXT_LEN];

#if RENDER_ENGINE_DEBUG
	/* Two clock reads per call plus one pair per widget write. The engine is
	 * called a handful of times per poll cycle, so the probe cost is far below
	 * the quantities it measures — and it compiles out entirely in release. */
	int64_t call_start_us = esp_timer_get_time();
	int64_t write_us = 0;
	engine->stats.calls++;
#endif

	for (size_t i = 0; i < engine->count; i++) {
		render_binding_t *b = &engine->bindings[i];

#if RENDER_ENGINE_DEBUG
		engine->stats.examined++;
#endif

		if (lv_obj_get_screen(b->target) != lv_screen_active()) {
			continue;
		}

		if (b->packet_type != packet_type) {
			continue;
		}

#if RENDER_ENGINE_DEBUG
		engine->stats.evaluated++;
#endif

		if (!b->formatter(data, b->ctx, tmp, sizeof(tmp))) {
			continue;
		}

		if (strcmp(tmp, b->cache) != 0) {
#if RENDER_ENGINE_DEBUG
			if (engine->trace) {
				bool active = b->screen == (render_target_t)lv_screen_active();
				ESP_LOGI(TAG, "upd #%u %s screen=%s (%s) '%s' -> '%s'", (unsigned)i, b->name ? b->name : "?",
						 render_engine_screen_name(engine, b->screen), active ? "active" : "bg", b->cache, tmp);
			}
			b->update_count++;
			engine->stats.applied++;
			int64_t write_start_us = esp_timer_get_time();
#endif
			if (b->update_cb) {
				b->update_cb(b->target, tmp);
			}
#if RENDER_ENGINE_DEBUG
			write_us += esp_timer_get_time() - write_start_us;
#endif
			size_t cache_size = sizeof(b->cache);
			size_t max_copy = cache_size > 0 ? cache_size - 1 : 0;
			if (max_copy > sizeof(tmp) - 1) {
				max_copy = sizeof(tmp) - 1;
			}
			size_t len = strnlen(tmp, max_copy);
			if (cache_size > 0) {
				memcpy(b->cache, tmp, len);
				b->cache[len] = '\0';
			}
		}
	}

#if RENDER_ENGINE_DEBUG
	int64_t call_us = esp_timer_get_time() - call_start_us;
	engine->stats.write_us += (uint64_t)write_us;
	engine->stats.scan_us += (uint64_t)(call_us - write_us);
	if (call_us > (int64_t)engine->stats.max_call_us) {
		engine->stats.max_call_us = (uint32_t)call_us;
	}
#endif
}

void render_engine_reset_bindings(render_engine_t *engine) {
	if (!engine) {
		return;
	}

	memset(engine->bindings, 0, sizeof(engine->bindings));
	engine->count = 0;

#if RENDER_ENGINE_DEBUG
	/* The screen registry indexes the same dead widgets the bindings did, and
	 * skin_builder registers on every build: left in place it fills up after a
	 * couple of loads, and screen_name() can match a recycled heap address to
	 * the previous skin's name. dropped goes with it — it counts overflow of
	 * the table that was just emptied. */
	memset(engine->screens, 0, sizeof(engine->screens));
	engine->screen_count = 0;
	engine->dropped = 0;

	render_debug_overlay_reset();
#endif

	/* engine->stats is left alone on purpose: those are cumulative cost
	 * counters with their own reset (render_engine_reset_stats()). */
}

/* ── Built-in update callbacks ──────────────────────────────────────────── */

void render_cb_label(render_target_t target, const char *text) { lv_label_set_text((lv_obj_t *)target, text); }

void render_cb_bar(render_target_t target, const char *text) {
	lv_obj_t *bar = (lv_obj_t *)target;
	float fval = strtof(text, NULL);
	lv_bar_set_value(bar, (int32_t)fval, LV_ANIM_OFF);

	bar_thresholds_t *th = (bar_thresholds_t *)lv_obj_get_user_data(bar);
	if (!th || th->count == 0)
		return;

	lv_color_t color = lv_color_make(th->entries[0].r, th->entries[0].g, th->entries[0].b);
	for (uint8_t i = 0; i < th->count; i++) {
		if (fval >= th->entries[i].value)
			color = lv_color_make(th->entries[i].r, th->entries[i].g, th->entries[i].b);
	}
	lv_obj_set_style_bg_color(bar, color, LV_PART_INDICATOR);
}

void render_cb_indicator(render_target_t target, const char *text) {
	lv_obj_t *obj = (lv_obj_t *)target;
	indicator_config_t *cfg = (indicator_config_t *)lv_obj_get_user_data(obj);
	if (!cfg)
		return;

	float fval = strtof(text, NULL);
	bool on;

	if (cfg->bit_mask > 0) {
		on = ((uint8_t)fval & cfg->bit_mask) != 0;
	} else {
		on = fval >= cfg->threshold_on;
	}

	if (on) {
		lv_obj_set_style_bg_color(obj, lv_color_make(cfg->on_r, cfg->on_g, cfg->on_b), LV_PART_MAIN);
	} else {
		lv_obj_set_style_bg_color(obj, lv_color_make(cfg->off_r, cfg->off_g, cfg->off_b), LV_PART_MAIN);
	}
}

void render_cb_led_strip(render_target_t target, const char *text) {
	lv_obj_t *obj = (lv_obj_t *)target;
	led_strip_config_t *lsc = (led_strip_config_t *)lv_obj_get_user_data(obj);
	if (!lsc || lsc->thresholds_count == 0) {
		return;
	}
	float fval = strtof(text, NULL);

	float ratio = (fval - lsc->min_val) / (lsc->max_val - lsc->min_val);

	int leds_lit = LV_MAX(0, LV_MIN((int)(ratio * lsc->led_count), lsc->led_count));

	float range = lsc->max_val - lsc->min_val;

	bool blinking = lsc->blink_above_config.on_ms > 0 && fval >= lsc->blink_above_config.value;
	bool blink_off = false;
	if (blinking) {
		uint32_t period = lsc->blink_above_config.on_ms + lsc->blink_above_config.off_ms;
		blink_off = (lv_tick_get() % period) >= lsc->blink_above_config.on_ms;
	}

	for (uint8_t i = 0; i < lsc->led_count; i++) {
		lv_obj_t *led = lv_obj_get_child(obj, i);
		if (!led) {
			continue;
		}

		lv_color_t color_off = lv_color_make(lsc->color_off.r, lsc->color_off.g, lsc->color_off.b);

		if (i < leds_lit && !blink_off) {
			float led_val = lsc->min_val + (range * (i + 0.5f)) / lsc->led_count;
			lv_color_t color = lv_color_make(lsc->thresholds[0].r, lsc->thresholds[0].g, lsc->thresholds[0].b);
			for (uint8_t t = 0; t < lsc->thresholds_count; t++) {
				if (led_val >= lsc->thresholds[t].value) {
					color = lv_color_make(lsc->thresholds[t].r, lsc->thresholds[t].g, lsc->thresholds[t].b);
				}
			}
			lv_obj_set_style_bg_color(led, color, LV_PART_MAIN);
		} else {
			lv_obj_set_style_bg_color(led, color_off, LV_PART_MAIN);
		}
	}
}

/* Push the latest snapshot of every group in @p dirty (DIRTY_* bits) through
 * the bindings. Groups that never received a packet are skipped by their
 * getter, so an all-ones mask is safe before any telemetry has arrived. */
static int apply_groups(render_engine_t *engine, uint32_t dirty) {
	int updated = 0;

	if (dirty & DIRTY_POWERTRAIN) {
		telemetry_powertrain_t pt;
		if (telemetry_consumer_get_powertrain(&pt)) {
			render_engine_update(engine, TELEM_PKT_POWERTRAIN, &pt);
			updated++;
		}
	}

	if (dirty & DIRTY_ELECTRONICS) {
		telemetry_electronics_t el;
		if (telemetry_consumer_get_electronics(&el)) {
			render_engine_update(engine, TELEM_PKT_ELECTRONICS, &el);
			updated++;
		}
	}

	if (dirty & DIRTY_SESSION) {
		telemetry_session_t ses;
		if (telemetry_consumer_get_session(&ses)) {
			render_engine_update(engine, TELEM_PKT_SESSION, &ses);
			updated++;
		}
	}

	if (dirty & DIRTY_TYRES) {
		telemetry_tyres_t ty;
		if (telemetry_consumer_get_tyres(&ty)) {
			render_engine_update(engine, TELEM_PKT_TYRES, &ty);
			updated++;
		}
	}

	if (dirty & DIRTY_SESSION_INFO) {
		telemetry_session_id_t sid;
		if (telemetry_consumer_get_session_id(&sid)) {
			render_engine_update(engine, TELEM_PKT_SESSION_ID, &sid);
			updated++;
		}
	}

	return updated;
}

int render_engine_poll_telemetry(render_engine_t *engine) { return apply_groups(engine, telemetry_consumer_take_dirty()); }

int render_engine_refresh_all(render_engine_t *engine) {
	/* Deliberately leaves the dirty bits alone: a packet that landed since the
	 * last poll is still pending for the next one, and taking the bits here
	 * would only race the parser for no benefit — this call already applies
	 * the newest snapshot of every group. */
	return apply_groups(engine, DIRTY_POWERTRAIN | DIRTY_SESSION | DIRTY_ELECTRONICS | DIRTY_TYRES |
									DIRTY_SESSION_INFO);
}

/* ── Debug instrumentation ──────────────────────────────────────────────── */

#if RENDER_ENGINE_DEBUG

void render_engine_register_screen(render_engine_t *engine, render_target_t screen, const char *name) {
	if (!engine || !screen || engine->screen_count >= RENDER_MAX_SCREENS) {
		return;
	}

	size_t idx = engine->screen_count;
	engine->screens[idx].obj = screen;
	if (name) {
		strncpy(engine->screens[idx].name, name, RENDER_MAX_NAME_LEN - 1);
		engine->screens[idx].name[RENDER_MAX_NAME_LEN - 1] = '\0';
	} else {
		engine->screens[idx].name[0] = '\0';
	}
	engine->screen_count++;
}

static bool screen_is_registered(const render_engine_t *engine, render_target_t screen) {
	if (!engine || !screen) {
		return false;
	}
	for (uint8_t i = 0; i < engine->screen_count; i++) {
		if (engine->screens[i].obj == screen) {
			return true;
		}
	}
	return false;
}

const char *render_engine_screen_name(const render_engine_t *engine, render_target_t screen) {
	if (!engine || !screen) {
		return "?";
	}
	for (uint8_t i = 0; i < engine->screen_count; i++) {
		if (engine->screens[i].obj == screen) {
			return engine->screens[i].name;
		}
	}
	return "?";
}

void render_engine_reset_stats(render_engine_t *engine) {
	if (!engine) {
		return;
	}
	memset(&engine->stats, 0, sizeof(engine->stats));

	/* Per-binding counters go too, otherwise the overlay's first sample after
	 * a reset sees a jump from the old totals and reports a phantom burst. */
	for (size_t i = 0; i < engine->count; i++) {
		engine->bindings[i].update_count = 0;
	}
}

void render_engine_set_trace(render_engine_t *engine, bool enable) {
	if (!engine) {
		return;
	}
	engine->trace = enable;
	ESP_LOGI(TAG, "Update trace %s", enable ? "enabled" : "disabled");
}

void render_engine_dump_bindings(const render_engine_t *engine) {
	if (!engine) {
		return;
	}

	ESP_LOGI(TAG, "bindings %u/%d (dropped %u) | screens %u", (unsigned)engine->count, RENDER_MAX_BINDINGS,
			 (unsigned)engine->dropped, (unsigned)engine->screen_count);
	ESP_LOGI(TAG, " idx  %-34s %-24s  pkt   updates  value", "binding", "screen");

	for (size_t i = 0; i < engine->count; i++) {
		const render_binding_t *b = &engine->bindings[i];
		ESP_LOGI(TAG, " %3u  %-34s %-24s  0x%02X  %7u  %s", (unsigned)i, b->name ? b->name : "?",
				 render_engine_screen_name(engine, b->screen), (unsigned)b->packet_type, (unsigned)b->update_count,
				 b->cache);
	}

	/* Per-screen binding counts — bindings whose screen was never registered
	 * are reported together under "?". */
	for (uint8_t s = 0; s < engine->screen_count; s++) {
		size_t n = 0;
		for (size_t i = 0; i < engine->count; i++) {
			if (engine->bindings[i].screen == engine->screens[s].obj) {
				n++;
			}
		}
		ESP_LOGI(TAG, " screen '%s': %u binding(s)", engine->screens[s].name, (unsigned)n);
	}

	size_t orphans = 0;
	for (size_t i = 0; i < engine->count; i++) {
		if (!screen_is_registered(engine, engine->bindings[i].screen)) {
			orphans++;
		}
	}
	if (orphans > 0) {
		ESP_LOGW(TAG, " %u binding(s) on unregistered screen(s)", (unsigned)orphans);
	}
}

#endif /* RENDER_ENGINE_DEBUG */
