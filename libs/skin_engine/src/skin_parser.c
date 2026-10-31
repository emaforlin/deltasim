#include "skin_parser.h"
#include "cJSON.h"
#include "skin_color.h"

#ifdef ESP_PLATFORM
#include "esp_log.h"
#else
#include "esp_compat.h"
#endif
#include "skin_types.h"
#include <stdint.h>
#include <string.h>

static const char *SKIN_PARSER_TAG = "SKIN_PARSER";

/* ── Helpers ────────────────────────────────────────────────────────────── */
static void safe_strncpy(char *dst, const char *src, size_t n) {
	if (!src) {
		dst[0] = '\0';
		return;
	}
	strncpy(dst, src, n - 1);
	dst[n - 1] = '\0';
}

static skin_color_t parse_color_field(const cJSON *obj, const char *field) {
	skin_color_t c = {0xFF, 0x00, 0x00, 0x00};
	const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, field);
	if (cJSON_IsString(item) && item->valuestring) {
		skin_color_parse(item->valuestring, &c);
	}
	return c;
}

static int parse_field_int(const cJSON *obj, const char *field, int def) {
	const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, field);
	return cJSON_IsNumber(item) ? (int)item->valuedouble : def;
}

static float parse_field_float(const cJSON *obj, const char *field, float def) {
	const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, field);
	return cJSON_IsNumber(item) ? (float)item->valuedouble : def;
}

static skin_align_t parse_align(const cJSON *obj, const char *field) {
	const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, field);
	if (!cJSON_IsString(item) || !item->valuestring) {
		return SKIN_ALIGN_LEFT;
	}

	if (strcmp(item->valuestring, "center") == 0)
		return SKIN_ALIGN_CENTER;
	if (strcmp(item->valuestring, "right") == 0)
		return SKIN_ALIGN_RIGHT;
	return SKIN_ALIGN_LEFT;
}

/* Strict, for the keys that came with #93: a color that does not parse is an
 * authoring error, not black. */
static bool parse_rgb_strict(const cJSON *item, led_strip_rgb_t *out) {
	skin_color_t c;
	if (!cJSON_IsString(item) || !item->valuestring || !skin_color_parse(item->valuestring, &c)) {
		return false;
	}
	out->r = c.r;
	out->g = c.g;
	out->b = c.b;
	return true;
}

/* blink.on_time / blink.off_time: @p def when absent, else a number of ms in
 * [LED_STRIP_BLINK_MS_MIN, LED_STRIP_BLINK_MS_MAX]. False on anything else. */
static bool parse_blink_ms(const cJSON *jblink, const char *key, uint16_t def, uint16_t *out) {
	const cJSON *item = cJSON_GetObjectItemCaseSensitive(jblink, key);
	if (!item) {
		*out = def;
		return true;
	}
	if (!cJSON_IsNumber(item) || item->valuedouble < LED_STRIP_BLINK_MS_MIN ||
		item->valuedouble > LED_STRIP_BLINK_MS_MAX) {
		return false;
	}
	*out = (uint16_t)item->valuedouble;
	return true;
}

/* The blink: a "blink" object, `"blink": false`, or nothing. With nothing the
 * strip blinks once full (blink_above = max_val), as before the object
 * existed. A pre-#93 top-level blink_above is still honoured, unchecked, so
 * those skins keep their meaning: 0 or less never blinks (the builder only
 * armed the blink above 0), and neither does a value above max_val. */
static int parse_led_strip_blink(const cJSON *jw, skin_widget_desc_t *w, int si, int wi) {
	w->led_strip.blink.blink_above = w->led_strip.max_val;
	w->led_strip.blink.on_ms = LED_STRIP_BLINK_ON_MS_DEFAULT;
	w->led_strip.blink.off_ms = LED_STRIP_BLINK_OFF_MS_DEFAULT;
	w->led_strip.blink.has_color = false;

	const cJSON *jblink = cJSON_GetObjectItemCaseSensitive(jw, "blink");
	const cJSON *jlegacy = cJSON_GetObjectItemCaseSensitive(jw, "blink_above");

	if (cJSON_GetObjectItemCaseSensitive(jw, "blink_color")) {
		ESP_LOGW(SKIN_PARSER_TAG, "page %d widget %d: led_strip blink_color ignored, it goes in \"blink\"", si, wi);
	}

	if (!jblink) {
		if (cJSON_IsNumber(jlegacy)) {
			ESP_LOGW(SKIN_PARSER_TAG, "page %d widget %d: led_strip blink_above is deprecated, use blink.blink_above",
					 si, wi);
			w->led_strip.blink.blink_above = (float)jlegacy->valuedouble;
			if (w->led_strip.blink.blink_above <= 0.0f) {
				w->led_strip.blink.on_ms = 0;
			}
		}
		return SKIN_PARSE_OK;
	}

	if (jlegacy) {
		ESP_LOGW(SKIN_PARSER_TAG, "page %d widget %d: led_strip blink_above ignored, \"blink\" wins", si, wi);
	}

	if (cJSON_IsFalse(jblink)) {
		w->led_strip.blink.on_ms = 0;
		return SKIN_PARSE_OK;
	}
	if (!cJSON_IsObject(jblink)) {
		ESP_LOGE(SKIN_PARSER_TAG, "page %d widget %d: led_strip blink must be an object or false", si, wi);
		return SKIN_PARSE_ERR_INVALID_WIDGET;
	}

	const cJSON *jabove = cJSON_GetObjectItemCaseSensitive(jblink, "blink_above");
	if (jabove && !cJSON_IsNumber(jabove)) {
		ESP_LOGE(SKIN_PARSER_TAG, "page %d widget %d: led_strip blink_above must be a number", si, wi);
		return SKIN_PARSE_ERR_INVALID_WIDGET;
	}
	w->led_strip.blink.blink_above = parse_field_float(jblink, "blink_above", w->led_strip.max_val);
	if (w->led_strip.blink.blink_above < w->led_strip.min_val ||
		w->led_strip.blink.blink_above > w->led_strip.max_val) {
		ESP_LOGE(SKIN_PARSER_TAG,
				 "page %d widget %d: led_strip blink_above %.1f must be between min_val %.1f and max_val %.1f", si, wi,
				 (double)w->led_strip.blink.blink_above, (double)w->led_strip.min_val, (double)w->led_strip.max_val);
		return SKIN_PARSE_ERR_INVALID_WIDGET;
	}

	if (!parse_blink_ms(jblink, "on_time", LED_STRIP_BLINK_ON_MS_DEFAULT, &w->led_strip.blink.on_ms) ||
		!parse_blink_ms(jblink, "off_time", LED_STRIP_BLINK_OFF_MS_DEFAULT, &w->led_strip.blink.off_ms)) {
		ESP_LOGE(SKIN_PARSER_TAG, "page %d widget %d: led_strip blink on_time/off_time must be %d..%d ms", si, wi,
				 LED_STRIP_BLINK_MS_MIN, LED_STRIP_BLINK_MS_MAX);
		return SKIN_PARSE_ERR_INVALID_WIDGET;
	}

	const cJSON *jcolor = cJSON_GetObjectItemCaseSensitive(jblink, "blink_color");
	if (jcolor) {
		if (!parse_rgb_strict(jcolor, &w->led_strip.blink.color)) {
			ESP_LOGE(SKIN_PARSER_TAG, "page %d widget %d: led_strip blink_color is not a #RRGGBBAA color", si, wi);
			return SKIN_PARSE_ERR_INVALID_WIDGET;
		}
		w->led_strip.blink.has_color = true;
	}

	return SKIN_PARSE_OK;
}

/* The led_strip keys. Old keys keep their lenient defaults so every skin that
 * loaded before still does; a value the strip cannot show is rejected. */
static int parse_led_strip(const cJSON *jw, skin_widget_desc_t *w, int si, int wi) {
	w->type = SKIN_WIDGET_TYPE_LED_STRIP;

	const cJSON *jbind = cJSON_GetObjectItemCaseSensitive(jw, "binding");
	safe_strncpy(w->led_strip.binding, (cJSON_IsString(jbind) ? jbind->valuestring : ""), sizeof(w->led_strip.binding));

	w->led_strip.bg_color_off = parse_color_field(jw, "bg_color_off");
	w->led_strip.gap = (uint8_t)parse_field_int(jw, "gap", 0);

	const cJSON *jcount = cJSON_GetObjectItemCaseSensitive(jw, "led_count");
	if (!jcount) {
		ESP_LOGW(SKIN_PARSER_TAG, "page %d widget %d: led_strip has no led_count, no LEDs shown", si, wi);
	} else if (!cJSON_IsNumber(jcount) || jcount->valuedouble < 1.0) {
		ESP_LOGE(SKIN_PARSER_TAG, "page %d widget %d: led_strip led_count must be 1..%d", si, wi, LED_STRIP_MAX_LEDS);
		return SKIN_PARSE_ERR_INVALID_WIDGET;
	} else {
		w->led_strip.led_count =
			jcount->valuedouble > LED_STRIP_MAX_LEDS ? LED_STRIP_MAX_LEDS : (uint8_t)jcount->valuedouble;
	}

	w->led_strip.min_val = parse_field_float(jw, "min_val", 0.0f);
	w->led_strip.max_val = parse_field_float(jw, "max_val", 100.0f);
	if (!(w->led_strip.min_val < w->led_strip.max_val)) {
		ESP_LOGE(SKIN_PARSER_TAG, "page %d widget %d: led_strip min_val %.1f must be below max_val %.1f", si, wi,
				 (double)w->led_strip.min_val, (double)w->led_strip.max_val);
		return SKIN_PARSE_ERR_INVALID_WIDGET;
	}

	const cJSON *jmode = cJSON_GetObjectItemCaseSensitive(jw, "fill_mode");
	if (!jmode) {
		w->led_strip.fill_mode = LED_STRIP_FILL_OUTSIDE_IN;
	} else if (cJSON_IsString(jmode) && jmode->valuestring && strcmp(jmode->valuestring, "outside_in") == 0) {
		w->led_strip.fill_mode = LED_STRIP_FILL_OUTSIDE_IN;
	} else if (cJSON_IsString(jmode) && jmode->valuestring && strcmp(jmode->valuestring, "left_to_right") == 0) {
		w->led_strip.fill_mode = LED_STRIP_FILL_LEFT_TO_RIGHT;
	} else {
		ESP_LOGE(SKIN_PARSER_TAG, "page %d widget %d: led_strip fill_mode must be \"outside_in\" or \"left_to_right\"",
				 si, wi);
		return SKIN_PARSE_ERR_INVALID_WIDGET;
	}

	const cJSON *jthresh = cJSON_GetObjectItemCaseSensitive(jw, "thresholds");
	int nthresh = cJSON_IsArray(jthresh) ? cJSON_GetArraySize(jthresh) : 0;
	if (nthresh > LED_STRIP_MAX_THRESHOLDS)
		nthresh = LED_STRIP_MAX_THRESHOLDS;
	w->led_strip.threshold_count = (uint8_t)nthresh;

	for (int i = 0; i < nthresh; i++) {
		const cJSON *jt = cJSON_GetArrayItem(jthresh, i);
		w->led_strip.thresholds[i].value = parse_field_float(jt, "value", 0.0f);
		w->led_strip.thresholds[i].color = parse_color_field(jt, "color");
	}

	/* One color per LED; a short list repeats its last entry. */
	const cJSON *jleds = cJSON_GetObjectItemCaseSensitive(jw, "leds");
	if (jleds) {
		if (!cJSON_IsArray(jleds)) {
			ESP_LOGE(SKIN_PARSER_TAG, "page %d widget %d: led_strip leds must be a list of colors", si, wi);
			return SKIN_PARSE_ERR_INVALID_WIDGET;
		}
		int nleds = cJSON_GetArraySize(jleds);
		for (int i = 0; i < nleds; i++) {
			led_strip_rgb_t c;
			if (!parse_rgb_strict(cJSON_GetArrayItem(jleds, i), &c)) {
				ESP_LOGE(SKIN_PARSER_TAG, "page %d widget %d: led_strip leds[%d] is not a #RRGGBBAA color", si, wi, i);
				return SKIN_PARSE_ERR_INVALID_WIDGET;
			}
			if (i < w->led_strip.led_count) {
				w->led_strip.leds[i] = c;
			}
		}
		if (nleds > 0) {
			for (int i = nleds; i < w->led_strip.led_count; i++) {
				w->led_strip.leds[i] = w->led_strip.leds[nleds - 1];
			}
			w->led_strip.leds_count = w->led_strip.led_count;
		}
	}
	return parse_led_strip_blink(jw, w, si, wi);
}

static int parse_widget(const cJSON *jw, skin_widget_desc_t *w, int si, int wi) {
	memset(w, 0, sizeof(*w));

	/* Geometry */
	w->x = (int16_t)parse_field_int(jw, "x", 0);
	w->y = (int16_t)parse_field_int(jw, "y", 0);
	w->w = (int16_t)parse_field_int(jw, "w", 0);
	w->h = (int16_t)parse_field_int(jw, "h", 0);

	w->opacity = (uint8_t)parse_field_int(jw, "opacity", 255);

	/* Type */
	const cJSON *jtype = cJSON_GetObjectItemCaseSensitive(jw, "type");
	const char *tstr = (cJSON_IsString(jtype) && jtype->valuestring) ? jtype->valuestring : "";

	ESP_LOGD(SKIN_PARSER_TAG, "Widget type: %s", tstr);
	if (strcmp(tstr, "label") == 0) {
		w->type = SKIN_WIDGET_TYPE_LABEL;

		const cJSON *jfont = cJSON_GetObjectItemCaseSensitive(jw, "font");
		safe_strncpy(w->label.font_id, (cJSON_IsString(jfont) && jfont->valuestring) ? jfont->valuestring : "",
					 sizeof(w->label.font_id));

		w->label.text_color = parse_color_field(jw, "text_color");
		w->label.align = parse_align(jw, "align");

		ESP_LOGD(SKIN_PARSER_TAG, "Label font_id: %s", w->label.font_id);
		ESP_LOGD(SKIN_PARSER_TAG, "Label text_color: #%02X%02X%02X%02X", w->label.text_color.a, w->label.text_color.r,
				 w->label.text_color.g, w->label.text_color.b);
		ESP_LOGD(SKIN_PARSER_TAG, "Label align: %d", w->label.align);

		/** Bind */
		const cJSON *jbind = cJSON_GetObjectItemCaseSensitive(jw, "binding");
		safe_strncpy(w->label.binding, (cJSON_IsString(jbind) ? jbind->valuestring : ""), sizeof(w->label.binding));

		/** Format */
		const cJSON *jfmt = cJSON_GetObjectItemCaseSensitive(jw, "format");
		safe_strncpy(w->label.format, (cJSON_IsString(jfmt) && jfmt->valuestring) ? jfmt->valuestring : "",
					 sizeof(w->label.format));

		/** Static text */
		const cJSON *jtext = cJSON_GetObjectItemCaseSensitive(jw, "static_text");
		safe_strncpy(w->label.static_text, (cJSON_IsString(jtext) && jtext->valuestring) ? jtext->valuestring : "---",
					 sizeof(w->label.static_text));

	} else if (strcmp(tstr, "rect") == 0) {
		w->type = SKIN_WIDGET_TYPE_RECT;

		w->rect.bg_color = parse_color_field(jw, "bg_color");
		w->rect.border_color = parse_color_field(jw, "border_color");
		w->rect.border_width = (uint8_t)parse_field_int(jw, "border_width", 0);
		w->rect.border_radius = (uint8_t)parse_field_int(jw, "radius", 0);

	} else if (strcmp(tstr, "image") == 0) {
		w->type = SKIN_WIDGET_TYPE_IMAGE;

		const cJSON *jsrc = cJSON_GetObjectItemCaseSensitive(jw, "src");
		safe_strncpy(w->image.src, (cJSON_IsString(jsrc) && jsrc->valuestring) ? jsrc->valuestring : "",
					 sizeof(w->image.src));
	} else if (strcmp(tstr, "bar") == 0) {
		w->type = SKIN_WIDGET_TYPE_BAR;

		w->bar.min_val = parse_field_float(jw, "min_val", 0.0);
		w->bar.max_val = parse_field_float(jw, "max_val", 100.0);
		w->bar.bg_color = parse_color_field(jw, "bg_color");

		const cJSON *jbind = cJSON_GetObjectItemCaseSensitive(jw, "binding");
		safe_strncpy(w->bar.binding, (cJSON_IsString(jbind) ? jbind->valuestring : ""), sizeof(w->bar.binding));

		w->bar.direction = (uint8_t)parse_field_int(jw, "direction", 0);

		const cJSON *jthresh = cJSON_GetObjectItemCaseSensitive(jw, "thresholds");
		int nthresh = cJSON_IsArray(jthresh) ? cJSON_GetArraySize(jthresh) : 0;
		if (nthresh > 8)
			nthresh = 8;
		w->bar.threshold_count = (uint8_t)nthresh;

		for (int i = 0; i < nthresh; i++) {
			const cJSON *jt = cJSON_GetArrayItem(jthresh, i);
			w->bar.thresholds[i].value = parse_field_float(jt, "value", 0.0f);
			w->bar.thresholds[i].color = parse_color_field(jt, "color");
		}
	} else if (strcmp(tstr, "indicator") == 0) {
		w->type = SKIN_WIDGET_TYPE_INDICATOR;

		const cJSON *jbind = cJSON_GetObjectItemCaseSensitive(jw, "binding");
		safe_strncpy(w->indicator.binding, (cJSON_IsString(jbind) ? jbind->valuestring : ""),
					 sizeof(w->indicator.binding));

		w->indicator.color_off = parse_color_field(jw, "color_off");
		w->indicator.color_on = parse_color_field(jw, "color_on");

		/* The rect's border keys */
		w->indicator.border_color = parse_color_field(jw, "border_color");
		w->indicator.border_width = (uint8_t)parse_field_int(jw, "border_width", 0);
		w->indicator.border_radius = (uint8_t)parse_field_int(jw, "radius", 0);

		int mask = parse_field_int(jw, "bit_mask", 0);
		if (mask > 0) {
			w->indicator.bit_mask = (uint8_t)mask;
			w->indicator.threshold_on = 0.0f;
		} else {
			w->indicator.bit_mask = 0;
			w->indicator.threshold_on = parse_field_float(jw, "threshold_on", 0.0f);
		}
	} else if (strcmp(tstr, "led_strip") == 0) {
		ESP_LOGD(SKIN_PARSER_TAG, "Parsing LED strip widget");
		return parse_led_strip(jw, w, si, wi);
	}

	return SKIN_PARSE_OK;
}

/* ── Public function ────────────────────────────────────────────────────── */
int skin_json_parse(const char *json_str, skin_desc_t *out) {
	if (!json_str || !out) {
		return SKIN_PARSE_ERR_NULL_ARG;
	}

	memset(out, 0, sizeof(*out));

	cJSON *root = cJSON_Parse(json_str);
	if (!root) {
		return SKIN_PARSE_ERR_MALFORMED;
	}

	cJSON *sver = cJSON_GetObjectItemCaseSensitive(root, "schema_version");
	if (!cJSON_IsNumber(sver) || (int)sver->valuedouble != SKIN_SCHEMA_VERSION) {
		cJSON_Delete(root);
		return SKIN_PARSE_ERR_VERSION;
	}

	out->schema_version = SKIN_SCHEMA_VERSION;

	/* Top Level metadata */
	const cJSON *jname = cJSON_GetObjectItemCaseSensitive(root, "name");
	safe_strncpy(out->name, (cJSON_IsString(jname) ? jname->valuestring : ""), sizeof(out->name));

	const cJSON *jres = cJSON_GetObjectItemCaseSensitive(root, "resolution");
	if (cJSON_IsArray(jres) && cJSON_GetArraySize(jres) == 2) {
		const cJSON *jx = cJSON_GetArrayItem(jres, 0);
		const cJSON *jy = cJSON_GetArrayItem(jres, 1);
		if (cJSON_IsNumber(jx) && cJSON_IsNumber(jy)) {
			out->res_w = (uint16_t)jx->valuedouble;
			out->res_h = (uint16_t)jy->valuedouble;
		}
	}

	/* pages array ── required */
	const cJSON *jpages = cJSON_GetObjectItemCaseSensitive(root, "pages");
	if (!cJSON_IsArray(jpages) || cJSON_GetArraySize(jpages) == 0) {
		cJSON_Delete(root);
		return SKIN_PARSE_ERR_NO_PAGE;
	}

	int npages = cJSON_GetArraySize(jpages);
	if (npages > SKIN_MAX_PAGES_DESC) {
		npages = SKIN_MAX_PAGES_DESC;
	}

	out->page_count = (uint8_t)npages;

	for (int si = 0; si < npages; si++) {
		const cJSON *js = cJSON_GetArrayItem(jpages, si);
		skin_page_desc_t *sc = &out->pages[si];
		memset(sc, 0, sizeof(*sc));

		/* Page name */
		const cJSON *jsn = cJSON_GetObjectItemCaseSensitive(js, "name");
		safe_strncpy(sc->name, (cJSON_IsString(jsn) ? jsn->valuestring : ""), sizeof(sc->name));

		/* Background color */
		sc->bg_color = parse_color_field(js, "bg_color");

		/* Parse widgets */
		const cJSON *jwidgets = cJSON_GetObjectItemCaseSensitive(js, "widgets");
		if (!cJSON_IsArray(jwidgets)) {
			continue;
		}

		int nwidgets = cJSON_GetArraySize(jwidgets);
		if (nwidgets > SKIN_MAX_WIDGETS_DESC) {
			nwidgets = SKIN_MAX_WIDGETS_DESC;
		}
		sc->widget_count = (uint8_t)nwidgets;

		for (int wi = 0; wi < nwidgets; wi++) {
			int ret = parse_widget(cJSON_GetArrayItem(jwidgets, wi), &sc->widgets[wi], si, wi);
			if (ret != SKIN_PARSE_OK) {
				cJSON_Delete(root);
				return ret;
			}
		}
	}

	cJSON_Delete(root);
	return SKIN_PARSE_OK;
}