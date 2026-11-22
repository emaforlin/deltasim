#include "skin_builder.h"
#include "core/lv_obj_pos.h"

#ifdef ESP_PLATFORM
#include "esp_log.h"
#else
#include "esp_compat.h"
#endif
#include "misc/lv_style.h"
#include "misc/lv_text.h"
#include "misc/lv_types.h"
#include "render_engine.h"
#include "render_formatters.h"
#include "skin_types.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Every label, bar, indicator and led_strip takes one binding, and they are
 * bound on every page at load. A table smaller than the largest valid skin
 * drops the last bindings, and those widgets never update. */
#if RENDER_MAX_BINDINGS < SKIN_MAX_PAGES_DESC * SKIN_MAX_WIDGETS_DESC
#error "RENDER_MAX_BINDINGS is smaller than the largest skin the parser accepts"
#endif

static inline lv_color_t skin_color_to_lv(skin_color_t c) { return lv_color_make(c.r, c.g, c.b); }

static inline lv_text_align_t skin_align_to_lv(skin_align_t align) {
	switch (align) {
	case SKIN_ALIGN_LEFT:
		return LV_TEXT_ALIGN_LEFT;
	case SKIN_ALIGN_CENTER:
		return LV_TEXT_ALIGN_CENTER;
	case SKIN_ALIGN_RIGHT:
		return LV_TEXT_ALIGN_RIGHT;
	default:
		return LV_TEXT_ALIGN_AUTO;
	}
}

/**
 * @brief Attach a heap config to a widget so it dies with the widget.
 *
 * lv_obj_set_user_data() is a plain assignment — lv_obj_delete() does not free
 * what it points at. Pairing it with lv_event_free_user_data_cb() on
 * LV_EVENT_DELETE (the LVGL-provided helper, used the same way internally in
 * lv_obj.c and lv_observer.c) ties the config to the widget's lifetime, so a
 * skin unload no longer leaks one allocation per bar, indicator and LED strip.
 *
 * @p cfg must come from lv_malloc(), because the callback frees it with
 * lv_free().
 */
static void skin_bind_user_data(lv_obj_t *obj, void *cfg) {
	if (!obj || !cfg) {
		return;
	}
	lv_obj_set_user_data(obj, cfg);
	lv_obj_add_event_cb(obj, lv_event_free_user_data_cb, LV_EVENT_DELETE, cfg);
}

void build_page(const skin_page_desc_t *desc, lv_obj_t *parent, uint16_t res_w, uint16_t res_h) {
	lv_obj_set_size(parent, res_w, res_h);
	lv_obj_set_scrollbar_mode(parent, LV_SCROLLBAR_MODE_OFF);
	lv_obj_set_style_pad_all(parent, 0, 0);
	lv_obj_set_style_border_width(parent, 0, 0);
	lv_obj_set_style_bg_color(parent, skin_color_to_lv(desc->bg_color), 0);
	lv_obj_set_style_bg_opa(parent, desc->bg_color.a, 0);
}

void build_label_widget(skin_engine_t *engine, const skin_widget_desc_t *desc, lv_obj_t *parent) {
	lv_obj_set_style_text_color(parent, skin_color_to_lv(desc->label.text_color), 0);
	lv_obj_set_style_text_opa(parent, desc->label.text_color.a, 0);

	lv_obj_set_style_text_align(parent, skin_align_to_lv(desc->label.align), 0);

	if (desc->label.font_id[0] != '\0') {
		const lv_font_t *font = skin_engine_get_font(engine, desc->label.font_id);
		if (font) {
			lv_obj_set_style_text_font(parent, font, 0);
		} else {
			ESP_LOGW("skin_builder", "Font asset not found: %s", desc->label.font_id);
		}
	}

	lv_label_set_text(parent, desc->label.static_text);
}

/* The rect's shape, shared by rect and indicator: fill, border and radius
 * replace the LVGL theme's, and the padding and scrollbar go. */
static void apply_rect_style(lv_obj_t *obj, skin_color_t bg_color, lv_opa_t bg_opa, skin_color_t border_color,
							 uint8_t border_width, uint8_t border_radius) {
	lv_obj_set_scrollbar_mode(obj, LV_SCROLLBAR_MODE_OFF);
	lv_obj_set_style_pad_all(obj, 0, 0);
	lv_obj_set_style_bg_color(obj, skin_color_to_lv(bg_color), 0);
	lv_obj_set_style_bg_opa(obj, bg_opa, 0);

	lv_obj_set_style_border_color(obj, skin_color_to_lv(border_color), 0);
	lv_obj_set_style_border_opa(obj, border_color.a, 0);

	lv_obj_set_style_border_width(obj, border_width, 0);
	lv_obj_set_style_radius(obj, border_radius, 0);
}

void build_rect_widget(const skin_widget_desc_t *desc, lv_obj_t *parent) {
	apply_rect_style(parent, desc->rect.bg_color, desc->rect.bg_color.a, desc->rect.border_color,
					 desc->rect.border_width, desc->rect.border_radius);
}

void build_image_widget(skin_engine_t *engine, const skin_widget_desc_t *desc, lv_obj_t *parent) {
	ESP_LOGD("skin_builder", "Building image: %s", desc->image.src);

	const lv_image_dsc_t *img = skin_engine_get_image(engine, desc->image.src);
	if (img) {
		lv_image_set_src(parent, img);
		lv_obj_set_style_image_opa(parent, 255, 0);
	} else {
		ESP_LOGW("skin_builder", "Image asset not found in registry: %s", desc->image.src);
	}
}

void build_bar_widget(skin_engine_t *engine, const skin_widget_desc_t *desc, lv_obj_t *bar) {
	lv_bar_set_range(bar, (int32_t)desc->bar.min_val, (int32_t)desc->bar.max_val);
	lv_bar_set_value(bar, (int32_t)desc->bar.min_val, LV_ANIM_OFF);

	lv_obj_set_style_bg_color(bar, skin_color_to_lv(desc->bar.bg_color), LV_PART_MAIN);
	lv_obj_set_style_bg_opa(bar, desc->bar.bg_color.a, LV_PART_MAIN);
	lv_obj_set_style_radius(bar, 0, LV_PART_MAIN);
	lv_obj_set_style_radius(bar, 0, LV_PART_INDICATOR);

	if (desc->bar.threshold_count > 0) {
		bar_thresholds_t *th = (bar_thresholds_t *)lv_malloc(sizeof(bar_thresholds_t));
		if (th) {
			th->count = desc->bar.threshold_count;
			for (uint8_t i = 0; i < th->count; i++) {
				th->entries[i].value = desc->bar.thresholds[i].value;
				th->entries[i].r = desc->bar.thresholds[i].color.r;
				th->entries[i].g = desc->bar.thresholds[i].color.g;
				th->entries[i].b = desc->bar.thresholds[i].color.b;
			}
			skin_bind_user_data(bar, th);
			lv_color_t initial = lv_color_make(th->entries[0].r, th->entries[0].g, th->entries[0].b);
			lv_obj_set_style_bg_color(bar, initial, LV_PART_INDICATOR);
			lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
		}
	}

	if (desc->bar.binding[0] != '\0' && engine->render) {
		const render_binding_entry_t *entry = render_binding_lookup(desc->bar.binding);
		if (entry) {
			render_engine_bind(engine->render, (render_target_t)bar, entry->packet_type, entry->formatter,
							   (const void *)(size_t)entry->field_offset, render_cb_bar, entry->key);
			ESP_LOGI("skin_builder", "Bound bar to '%s' (pkt=0x%02X)", desc->bar.binding, entry->packet_type);
		} else {
			ESP_LOGW("skin_builder", "Unknown binding key: '%s'", desc->bar.binding);
		}
	}
}

void build_indicator_widget(skin_engine_t *engine, const skin_widget_desc_t *desc, lv_obj_t *obj) {
	/* render_cb_indicator() switches only the fill color, so it stays opaque. */
	apply_rect_style(obj, desc->indicator.color_off, LV_OPA_COVER, desc->indicator.border_color,
					 desc->indicator.border_width, desc->indicator.border_radius);

	indicator_config_t *cfg = (indicator_config_t *)lv_malloc(sizeof(indicator_config_t));
	if (cfg) {
		cfg->bit_mask = desc->indicator.bit_mask;
		cfg->threshold_on = desc->indicator.threshold_on;
		cfg->on_r = desc->indicator.color_on.r;
		cfg->on_g = desc->indicator.color_on.g;
		cfg->on_b = desc->indicator.color_on.b;
		cfg->off_r = desc->indicator.color_off.r;
		cfg->off_g = desc->indicator.color_off.g;
		cfg->off_b = desc->indicator.color_off.b;
		skin_bind_user_data(obj, cfg);
	}

	if (desc->indicator.binding[0] != '\0' && engine->render) {
		const render_binding_entry_t *entry = render_binding_lookup(desc->indicator.binding);
		if (entry) {
			render_engine_bind(engine->render, (render_target_t)obj, entry->packet_type, entry->formatter,
							   (const void *)(size_t)entry->field_offset, render_cb_indicator, entry->key);
			ESP_LOGI("skin_builder", "Bound indicator to '%s' (pkt=0x%02X, mask=0x%02X)", desc->indicator.binding,
					 entry->packet_type, desc->indicator.bit_mask);
		} else {
			ESP_LOGW("skin_builder", "Unknown binding key: '%s'", desc->indicator.binding);
		}
	}
}

void build_led_strip_widget(skin_engine_t *engine, const skin_widget_desc_t *desc, lv_obj_t *obj) {
	lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(obj, 0, 0);
	lv_obj_set_style_pad_all(obj, 0, 0);
	lv_obj_set_scrollbar_mode(obj, LV_SCROLLBAR_MODE_OFF);

	lv_obj_set_layout(obj, LV_LAYOUT_FLEX);
	lv_obj_set_flex_flow(obj, LV_FLEX_FLOW_ROW);
	lv_obj_set_style_pad_column(obj, desc->led_strip.gap, 0);
	lv_obj_set_flex_align(obj, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	int16_t led_size = desc->h;
	if (led_size <= 0)
		led_size = 10;

	for (uint8_t i = 0; i < desc->led_strip.led_count; i++) {
		lv_obj_t *led = lv_obj_create(obj);
		lv_obj_set_size(led, led_size, led_size);
		lv_obj_set_style_radius(led, LV_RADIUS_CIRCLE, 0);
		lv_obj_set_style_bg_color(led, skin_color_to_lv(desc->led_strip.bg_color_off), LV_PART_MAIN);
		lv_obj_set_style_bg_opa(led, LV_OPA_COVER, LV_PART_MAIN);
		lv_obj_set_style_border_width(led, 0, 0);
		lv_obj_set_style_pad_all(led, 0, 0);
		lv_obj_set_scrollbar_mode(led, LV_SCROLLBAR_MODE_OFF);
	}

	if (desc->led_strip.threshold_count > 0 || desc->led_strip.leds_count > 0) {
		led_strip_config_t *lsc = (led_strip_config_t *)lv_malloc(sizeof(led_strip_config_t));
		if (lsc) {
			memset(lsc, 0, sizeof(*lsc));
			lsc->led_count = desc->led_strip.led_count;
			lsc->fill_mode = desc->led_strip.fill_mode;
			lsc->min_val = desc->led_strip.min_val;
			lsc->max_val = desc->led_strip.max_val;
			lsc->color_off.r = desc->led_strip.bg_color_off.r;
			lsc->color_off.g = desc->led_strip.bg_color_off.g;
			lsc->color_off.b = desc->led_strip.bg_color_off.b;

			/* Each LED's lit color is fixed by the skin: resolve it once here
			 * rather than per update. */
			led_strip_band_t bands[LED_STRIP_MAX_THRESHOLDS];
			for (uint8_t i = 0; i < desc->led_strip.threshold_count; i++) {
				bands[i].value = desc->led_strip.thresholds[i].value;
				bands[i].color.r = desc->led_strip.thresholds[i].color.r;
				bands[i].color.g = desc->led_strip.thresholds[i].color.g;
				bands[i].color.b = desc->led_strip.thresholds[i].color.b;
			}
			led_strip_resolve_colors(lsc->colors, desc->led_strip.led_count, desc->led_strip.fill_mode,
									 desc->led_strip.min_val, desc->led_strip.max_val, bands,
									 desc->led_strip.threshold_count, desc->led_strip.leds, desc->led_strip.leds_count);

			/* The parser always fills the blink: defaults, or on_ms 0 for
			 * "blink": false, which the render reads as never blinking. */
			lsc->blink_above_config.value = desc->led_strip.blink.blink_above;
			lsc->blink_above_config.on_ms = desc->led_strip.blink.on_ms;
			lsc->blink_above_config.off_ms = desc->led_strip.blink.off_ms;
			lsc->has_blink_color = desc->led_strip.blink.has_color;
			lsc->blink_color = desc->led_strip.blink.color;

			/* No value yet: render_engine_tick() leaves it alone, and the
			 * first update writes every LED. */
			lsc->applied_steps = LED_STRIP_STEPS_UNKNOWN;

			skin_bind_user_data(obj, lsc);
		} else {
			ESP_LOGW("skin_builder", "Failed to allocate memory for LED strip config");
		}
	} else {
		ESP_LOGW("skin_builder", "LED strip has neither thresholds nor leds defined");
	}

	if (desc->led_strip.binding[0] != '\0' && engine->render) {
		const render_binding_entry_t *entry = render_binding_lookup(desc->led_strip.binding);
		if (entry) {
			render_engine_bind(engine->render, (render_target_t)obj, entry->packet_type, entry->formatter,
							   (const void *)(size_t)entry->field_offset, render_cb_led_strip, entry->key);
			ESP_LOGI("skin_builder", "Bound LED strip to '%s' (pkt=0x%02X)", desc->led_strip.binding,
					 entry->packet_type);
		} else {
			ESP_LOGW("skin_builder", "Unknown binding key: '%s'", desc->led_strip.binding);
		}
	}
}

void build_widget(skin_engine_t *engine, const skin_widget_desc_t *desc, lv_obj_t *parent) {
	lv_obj_t *widget = NULL;

	switch (desc->type) {
	case SKIN_WIDGET_TYPE_LABEL:
		widget = lv_label_create(parent);
		build_label_widget(engine, desc, widget);
		if (desc->label.binding[0] != '\0' && engine->render) {
			const render_binding_entry_t *entry = render_binding_lookup(desc->label.binding);
			if (entry) {
				render_engine_bind(engine->render, (render_target_t)widget, entry->packet_type, entry->formatter,
								   (const void *)(size_t)entry->field_offset, render_cb_label, entry->key);
				ESP_LOGI("skin_builder", "Bound label to '%s' (pkt=0x%02X)", desc->label.binding, entry->packet_type);
			} else {
				ESP_LOGW("skin_builder", "Unknown binding key: '%s'", desc->label.binding);
			}
		}
		break;
	case SKIN_WIDGET_TYPE_RECT:
		widget = lv_obj_create(parent);
		build_rect_widget(desc, widget);
		break;
	case SKIN_WIDGET_TYPE_IMAGE:
		widget = lv_image_create(parent);
		build_image_widget(engine, desc, widget);
		break;
	case SKIN_WIDGET_TYPE_BAR:
		widget = lv_bar_create(parent);
		build_bar_widget(engine, desc, widget);
		break;
	case SKIN_WIDGET_TYPE_INDICATOR:
		widget = lv_obj_create(parent);
		build_indicator_widget(engine, desc, widget);
		break;
	case SKIN_WIDGET_TYPE_LED_STRIP:
		ESP_LOGD("skin_builder", "Building LED strip with %d LEDs", desc->led_strip.led_count);
		widget = lv_obj_create(parent);
		build_led_strip_widget(engine, desc, widget);
		break;
	default:
		break;
	}

	if (widget) {
		lv_obj_set_x(widget, desc->x);
		lv_obj_set_y(widget, desc->y);
		lv_obj_set_width(widget, desc->w > 0 ? desc->w : LV_SIZE_CONTENT);
		lv_obj_set_height(widget, desc->h > 0 ? desc->h : LV_SIZE_CONTENT);
		lv_obj_set_style_opa(widget, desc->opacity, 0);
	}
}

bool skin_builder_build_ui(skin_engine_t *engine, skin_desc_t *desc) {
	if (!desc || !engine) {
		return false;
	}

	engine->page_count = desc->page_count;

	for (uint8_t sc = 0; sc < desc->page_count; sc++) {
		lv_obj_t *page = lv_obj_create(NULL);
		engine->pages[sc] = page;

		/* Name the page before its widgets bind, so debug output can
		 * attribute each binding to its owner. No-op unless the render
		 * engine was built with debug instrumentation. */
		render_engine_register_screen(engine->render, (render_target_t)page, desc->pages[sc].name);

		// Build the page
		build_page(&desc->pages[sc], page, desc->res_w, desc->res_h);

		// Build the widgets
		for (uint8_t wd = 0; wd < desc->pages[sc].widget_count; wd++) {
			build_widget(engine, &desc->pages[sc].widgets[wd], page);
		}
	}

	return true;
}
