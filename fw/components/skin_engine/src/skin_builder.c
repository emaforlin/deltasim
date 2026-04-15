/**
 * @file skin_builder.c
 * @brief LVGL widget creation from skin_desc_t descriptors.
 *
 * This file is compiled only under ESP-IDF (depends on LVGL and esp_log).
 * Host unit-test builds do not compile this file.
 */

#include "skin_parser.h"
#include "skin_color.h"
#include "skin_assets.h"
#include "skin_binding.h"
#include "lvgl.h"
#include "esp_log.h"
#include <string.h>
#include <stddef.h>

static const char *TAG = "skin_builder";

/* ── Internal deferred binding record ─────────────────────────────────── */

typedef struct {
    lv_obj_t            *target;
    skin_binding_info_t  info;
} deferred_binding_t;

/* ── Helpers ────────────────────────────────────────────────────────────── */

static lv_color_t to_lv_color(skin_color_t c) {
    return lv_color_make(c.r, c.g, c.b);
}

static lv_opa_t to_lv_opa(uint8_t a) {
    return (lv_opa_t)a;
}

/* ── Widget builders ────────────────────────────────────────────────────── */

static lv_obj_t *build_label(lv_obj_t *parent,
                              const skin_widget_desc_t *wd,
                              const lv_font_t *font,
                              deferred_binding_t *bindings,
                              uint8_t *binding_count,
                              uint8_t max_bindings) {
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_pos(label, wd->x, wd->y);
    lv_obj_set_size(label, wd->w, wd->h);
    lv_obj_set_style_opa(label, to_lv_opa(wd->opacity), LV_PART_MAIN);

    lv_style_t *style = (lv_style_t *)lv_malloc(sizeof(lv_style_t));
    if (!style) {
        ESP_LOGE(TAG, "OOM allocating label style");
        return label;
    }
    lv_style_init(style);
    lv_style_set_text_color(style, to_lv_color(wd->label.text_color));
    lv_style_set_text_opa(style, to_lv_opa(wd->label.text_color.a));
    if (font) {
        lv_style_set_text_font(style, font);
    }

    switch (wd->label.align) {
    case SKIN_ALIGN_CENTER: lv_style_set_text_align(style, LV_TEXT_ALIGN_CENTER); break;
    case SKIN_ALIGN_RIGHT:  lv_style_set_text_align(style, LV_TEXT_ALIGN_RIGHT);  break;
    default:                lv_style_set_text_align(style, LV_TEXT_ALIGN_LEFT);   break;
    }
    lv_obj_add_style(label, style, LV_PART_MAIN);

    const char *init_text = wd->label.static_text[0] ? wd->label.static_text : "---";
    lv_label_set_text(label, init_text);

    /* Register deferred binding if the label has a binding key */
    if (wd->label.binding[0] != '\0' && *binding_count < max_bindings) {
        skin_binding_info_t info;
        if (skin_binding_resolve(wd->label.binding, &info)) {
            bindings[*binding_count].target = label;
            bindings[*binding_count].info   = info;
            (*binding_count)++;
        } else {
            ESP_LOGW(TAG, "Unknown binding key: %s", wd->label.binding);
        }
    }

    return label;
}

static lv_obj_t *build_rect(lv_obj_t *parent, const skin_widget_desc_t *wd) {
    lv_obj_t *rect = lv_obj_create(parent);
    lv_obj_set_pos(rect, wd->x, wd->y);
    lv_obj_set_size(rect, wd->w, wd->h);
    lv_obj_set_style_opa(rect, to_lv_opa(wd->opacity), LV_PART_MAIN);
    lv_obj_set_style_pad_all(rect, 0, LV_PART_MAIN);
    lv_obj_set_style_border_width(rect, 0, LV_PART_MAIN);
    lv_obj_clear_flag(rect, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_set_style_bg_color(rect, to_lv_color(wd->rect.bg_color), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(rect, to_lv_opa(wd->rect.bg_color.a), LV_PART_MAIN);
    lv_obj_set_style_border_color(rect, to_lv_color(wd->rect.border_color), LV_PART_MAIN);
    lv_obj_set_style_border_width(rect, wd->rect.border_width, LV_PART_MAIN);
    lv_obj_set_style_radius(rect, wd->rect.radius, LV_PART_MAIN);

    return rect;
}

static lv_obj_t *build_image(lv_obj_t *parent,
                              const skin_widget_desc_t *wd,
                              const lv_image_dsc_t *dsc) {
    lv_obj_t *img = lv_image_create(parent);
    lv_obj_set_pos(img, wd->x, wd->y);
    lv_obj_set_size(img, wd->w, wd->h);
    lv_obj_set_style_opa(img, to_lv_opa(wd->opacity), LV_PART_MAIN);
    if (dsc) {
        lv_image_set_src(img, dsc);
    }
    return img;
}

/* ── Public function ────────────────────────────────────────────────────── */

/**
 * @brief Build all LVGL widgets for a single screen descriptor.
 *
 * Must be called inside lvgl_port_lock().
 *
 * @param parent        Parent screen object (lv_obj_create(NULL) result).
 * @param sc            Screen descriptor.
 * @param asset_lookup  Opaque context; passed to skin_builder_asset_font_get()
 *                      and skin_builder_asset_image_get().
 * @param bindings      Output array to record deferred bindings.
 * @param binding_count In/out; incremented for each registered binding.
 * @param max_bindings  Capacity of the bindings array.
 */
void skin_builder_build_screen(lv_obj_t *parent,
                               const skin_screen_desc_t *sc,
                               void *asset_lookup,
                               deferred_binding_t *bindings,
                               uint8_t *binding_count,
                               uint8_t max_bindings) {
    if (!parent || !sc || !bindings || !binding_count) return;

    /* Apply background colour */
    lv_obj_set_style_bg_color(parent, to_lv_color(sc->bg_color), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(parent, to_lv_opa(sc->bg_color.a), LV_PART_MAIN);

    for (uint8_t i = 0; i < sc->widget_count; i++) {
        const skin_widget_desc_t *wd = &sc->widgets[i];

        switch (wd->type) {
        case SKIN_WIDGET_LABEL: {
            /* Font lookup is deferred to the asset manager (provided via
             * asset_lookup); for now pass NULL → use LVGL default font. */
            (void)asset_lookup;
            build_label(parent, wd, NULL, bindings, binding_count, max_bindings);
            break;
        }
        case SKIN_WIDGET_RECT:
            build_rect(parent, wd);
            break;
        case SKIN_WIDGET_IMAGE:
            build_image(parent, wd, NULL); /* image dsc lookup is asset-manager's job */
            break;
        default:
            ESP_LOGW(TAG, "Unknown widget type %d at index %u", wd->type, i);
            break;
        }
    }
}
