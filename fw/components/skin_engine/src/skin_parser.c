#include "skin_parser.h"
#include "skin_color.h"
#include "cJSON.h"
#include <string.h>
#include <stdint.h>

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

static skin_align_t parse_align(const cJSON *obj) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, "align");
    if (!cJSON_IsString(item) || !item->valuestring) {
        return SKIN_ALIGN_LEFT;
    }
    if (strcmp(item->valuestring, "center") == 0) return SKIN_ALIGN_CENTER;
    if (strcmp(item->valuestring, "right")  == 0) return SKIN_ALIGN_RIGHT;
    return SKIN_ALIGN_LEFT;
}

static int parse_int_field(const cJSON *obj, const char *field, int def) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, field);
    return cJSON_IsNumber(item) ? (int)item->valuedouble : def;
}

static void parse_widget(const cJSON *jw, skin_widget_desc_t *w) {
    memset(w, 0, sizeof(*w));

    /* Geometry */
    w->x       = (int16_t)parse_int_field(jw, "x", 0);
    w->y       = (int16_t)parse_int_field(jw, "y", 0);
    w->w       = (int16_t)parse_int_field(jw, "w", 0);
    w->h       = (int16_t)parse_int_field(jw, "h", 0);
    w->opacity = (uint8_t)parse_int_field(jw, "opacity", 255);

    /* Type */
    const cJSON *jtype = cJSON_GetObjectItemCaseSensitive(jw, "type");
    const char  *tstr  = (cJSON_IsString(jtype) && jtype->valuestring)
                         ? jtype->valuestring : "";

    if (strcmp(tstr, "label") == 0) {
        w->type = SKIN_WIDGET_LABEL;

        const cJSON *jfont = cJSON_GetObjectItemCaseSensitive(jw, "font");
        safe_strncpy(w->label.font_id,
                     (cJSON_IsString(jfont) ? jfont->valuestring : ""),
                     sizeof(w->label.font_id));

        w->label.text_color = parse_color_field(jw, "text_color");
        w->label.align      = parse_align(jw);

        const cJSON *jbind = cJSON_GetObjectItemCaseSensitive(jw, "binding");
        safe_strncpy(w->label.binding,
                     (cJSON_IsString(jbind) ? jbind->valuestring : ""),
                     sizeof(w->label.binding));

        const cJSON *jfmt = cJSON_GetObjectItemCaseSensitive(jw, "format");
        safe_strncpy(w->label.format,
                     (cJSON_IsString(jfmt) ? jfmt->valuestring : ""),
                     sizeof(w->label.format));

        const cJSON *jtxt = cJSON_GetObjectItemCaseSensitive(jw, "static_text");
        safe_strncpy(w->label.static_text,
                     (cJSON_IsString(jtxt) ? jtxt->valuestring : "---"),
                     sizeof(w->label.static_text));

    } else if (strcmp(tstr, "rect") == 0) {
        w->type = SKIN_WIDGET_RECT;

        w->rect.bg_color     = parse_color_field(jw, "bg_color");
        w->rect.border_color = parse_color_field(jw, "border_color");
        w->rect.border_width = (uint8_t)parse_int_field(jw, "border_width", 0);
        w->rect.radius       = (uint8_t)parse_int_field(jw, "radius", 0);

    } else if (strcmp(tstr, "image") == 0) {
        w->type = SKIN_WIDGET_IMAGE;

        const cJSON *jsrc = cJSON_GetObjectItemCaseSensitive(jw, "src");
        safe_strncpy(w->image.src,
                     (cJSON_IsString(jsrc) ? jsrc->valuestring : ""),
                     sizeof(w->image.src));
    }
    /* Unknown types are kept with type=SKIN_WIDGET_LABEL and empty fields */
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

    /* schema_version — required, must equal 1 */
    const cJSON *jver = cJSON_GetObjectItemCaseSensitive(root, "schema_version");
    if (!cJSON_IsNumber(jver) || (int)jver->valuedouble != 1) {
        cJSON_Delete(root);
        return SKIN_PARSE_ERR_VERSION;
    }
    out->schema_version = 1;

    /* Top-level metadata */
    const cJSON *jname = cJSON_GetObjectItemCaseSensitive(root, "name");
    safe_strncpy(out->name,
                 (cJSON_IsString(jname) ? jname->valuestring : ""),
                 sizeof(out->name));

    const cJSON *jres = cJSON_GetObjectItemCaseSensitive(root, "resolution");
    if (cJSON_IsArray(jres) && cJSON_GetArraySize(jres) >= 2) {
        out->res_w = (uint16_t)cJSON_GetArrayItem(jres, 0)->valuedouble;
        out->res_h = (uint16_t)cJSON_GetArrayItem(jres, 1)->valuedouble;
    }

    /* screens array — required */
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
        const cJSON      *js  = cJSON_GetArrayItem(jscreens, si);
        skin_screen_desc_t *sc = &out->screens[si];
        memset(sc, 0, sizeof(*sc));

        const cJSON *jsn = cJSON_GetObjectItemCaseSensitive(js, "name");
        safe_strncpy(sc->name,
                     (cJSON_IsString(jsn) ? jsn->valuestring : ""),
                     sizeof(sc->name));

        sc->bg_color = parse_color_field(js, "bg_color");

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
