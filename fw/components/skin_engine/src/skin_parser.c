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

static void parse_widget(const cJSON *jw, skin_widget_desc_t *w) {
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
		w->type = SKIN_WIDGET_TYPE_LED_STRIP;

		const cJSON *jbind = cJSON_GetObjectItemCaseSensitive(jw, "binding");
		safe_strncpy(w->led_strip.binding, (cJSON_IsString(jbind) ? jbind->valuestring : ""),
					 sizeof(w->led_strip.binding));

		w->led_strip.min_val = parse_field_float(jw, "min_val", 0.0f);
		w->led_strip.max_val = parse_field_float(jw, "max_val", 100.0f);
		w->led_strip.bg_color_off = parse_color_field(jw, "bg_color_off");

		int led_count = parse_field_int(jw, "led_count", 0);
		if (led_count > 20)
			led_count = 20;
		w->led_strip.led_count = (uint8_t)led_count;

		w->led_strip.gap = (uint8_t)parse_field_int(jw, "gap", 0);

		const cJSON *jthresh = cJSON_GetObjectItemCaseSensitive(jw, "thresholds");
		int nthresh = cJSON_IsArray(jthresh) ? cJSON_GetArraySize(jthresh) : 0;
		if (nthresh > 8)
			nthresh = 8;
		w->led_strip.threshold_count = (uint8_t)nthresh;

		for (int i = 0; i < nthresh; i++) {
			const cJSON *jt = cJSON_GetArrayItem(jthresh, i);
			w->led_strip.thresholds[i].value = parse_field_float(jt, "value", 0.0f);
			w->led_strip.thresholds[i].color = parse_color_field(jt, "color");
		}

		w->led_strip.blink_above = parse_field_float(jw, "blink_above", w->led_strip.max_val);
	}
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
	if (!cJSON_IsNumber(sver) || (int)sver->valuedouble != 1) {
		cJSON_Delete(root);
		return SKIN_PARSE_ERR_VERSION;
	}

	out->schema_version = 1;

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

	/* screens array ── required */
	const cJSON *jscreens = cJSON_GetObjectItemCaseSensitive(root, "screens");
	if (!cJSON_IsArray(jscreens) || cJSON_GetArraySize(jscreens) == 0) {
		cJSON_Delete(root);
		return SKIN_PARSE_ERR_NO_SCREEN;
	}

	int nscreens = cJSON_GetArraySize(jscreens);
	if (nscreens > SKIN_MAX_SCREENS_DESC) {
		nscreens = SKIN_MAX_SCREENS_DESC;
	}

	out->screen_count = (uint8_t)nscreens;

	for (int si = 0; si < nscreens; si++) {
		const cJSON *js = cJSON_GetArrayItem(jscreens, si);
		skin_screen_desc_t *sc = &out->screens[si];
		memset(sc, 0, sizeof(*sc));

		/* Screen name */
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
			parse_widget(cJSON_GetArrayItem(jwidgets, wi), &sc->widgets[wi]);
		}
	}

	cJSON_Delete(root);
	return SKIN_PARSE_OK;
}