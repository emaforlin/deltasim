#include "render_engine.h"
#include "lvgl.h"
#include "telemetry_consumer.h"
#include "telemetry_protocol.h"
#include <stdlib.h>
#include <string.h>

void render_engine_init(render_engine_t *engine) {
	engine->count = 0;
	memset(engine->bindings, 0, sizeof(engine->bindings));
}

void render_engine_bind(render_engine_t *engine, render_target_t target, telemetry_packet_type_t packet_type,
						render_fmt_fn_t formatter, const void *ctx, update_cb_t update_cb) {
	render_binding_t b = {.target = target,
						  .formatter = formatter,
						  .update_cb = update_cb,
						  .ctx = ctx,
						  .packet_type = packet_type,
						  .cache = {0}};

	if (engine->count < RENDER_MAX_BINDINGS) {
		engine->bindings[engine->count] = b;
		engine->count++;
	}
}

void render_engine_update(render_engine_t *engine, telemetry_packet_type_t packet_type, const void *data) {

	char tmp[RENDER_MAX_TEXT_LEN];

	for (size_t i = 0; i < engine->count; i++) {
		render_binding_t *b = &engine->bindings[i];

		if (b->packet_type != packet_type) {
			continue;
		}

		if (!b->formatter(data, b->ctx, tmp, sizeof(tmp))) {
			continue;
		}

		if (strcmp(tmp, b->cache) != 0) {
			if (b->update_cb) {
				b->update_cb(b->target, tmp);
			}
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

int render_engine_poll_telemetry(render_engine_t *engine) {
	int updated = 0;

	if (telemetry_consumer_has_new_dashboard()) {
		telemetry_powertrain_t pt;
		if (telemetry_consumer_get_powertrain(&pt)) {
			render_engine_update(engine, TELEM_PKT_POWERTRAIN, &pt);
			updated++;
		}

		telemetry_electronics_t el;
		if (telemetry_consumer_get_electronics(&el)) {
			render_engine_update(engine, TELEM_PKT_ELECTRONICS, &el);
			updated++;
		}

		telemetry_session_id_t sid;
		if (telemetry_consumer_get_session_id(&sid)) {
			render_engine_update(engine, TELEM_PKT_SESSION_ID, &sid);
			updated++;
		}

		telemetry_tyres_t ty;
		if (telemetry_consumer_get_tyres(&ty)) {
			render_engine_update(engine, TELEM_PKT_TYRES, &ty);
			updated++;
		}
	}

	if (telemetry_consumer_has_new_timing()) {
		telemetry_session_t ses;
		if (telemetry_consumer_get_session(&ses)) {
			render_engine_update(engine, TELEM_PKT_SESSION, &ses);
			updated++;
		}
	}

	return updated;
}
