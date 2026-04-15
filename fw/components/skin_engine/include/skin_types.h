/**
 * @file skin_types.h
 * @brief Internal descriptor types for the skin_engine component.
 *
 * These structs are plain C with no LVGL or ESP-IDF dependencies, so they
 * can be compiled on the host (simulation / unit-test build) as well as on
 * the target firmware.
 */

#ifndef SKIN_TYPES_H
#define SKIN_TYPES_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ── Capacity constants ────────────────────────────────────────────────── */

#define SKIN_MAX_SCREENS_DESC    4
#define SKIN_MAX_WIDGETS_DESC   64
#define SKIN_ASSET_PATH_MAX     64
#define SKIN_BINDING_KEY_MAX    64
#define SKIN_FORMAT_KEY_MAX     32
#define SKIN_TEXT_MAX           32
#define SKIN_NAME_MAX           64

/* ── Enumerations ──────────────────────────────────────────────────────── */

typedef enum {
    SKIN_WIDGET_LABEL = 0,
    SKIN_WIDGET_RECT  = 1,
    SKIN_WIDGET_IMAGE = 2,
} skin_widget_type_t;

typedef enum {
    SKIN_ALIGN_LEFT   = 0,
    SKIN_ALIGN_CENTER = 1,
    SKIN_ALIGN_RIGHT  = 2,
} skin_align_t;

/* ── Color ─────────────────────────────────────────────────────────────── */

/** ARGB colour decoded from a "#AARRGGBB" hex string. */
typedef struct {
    uint8_t a; /**< Alpha: 0 = transparent, 255 = opaque */
    uint8_t r;
    uint8_t g;
    uint8_t b;
} skin_color_t;

/* ── Widget descriptors ────────────────────────────────────────────────── */

typedef struct {
    int16_t            x, y;      /**< Position in pixels (top-left corner)  */
    int16_t            w, h;      /**< Size in pixels                         */
    uint8_t            opacity;   /**< 0–255; 255 = fully opaque              */
    skin_widget_type_t type;

    union {
        /** Fields specific to type == SKIN_WIDGET_LABEL */
        struct {
            char         font_id[SKIN_ASSET_PATH_MAX]; /**< Relative path to .bin font */
            skin_color_t text_color;
            skin_align_t align;
            char         binding[SKIN_BINDING_KEY_MAX]; /**< e.g. "powertrain.rpm" */
            char         format[SKIN_FORMAT_KEY_MAX];   /**< e.g. "uint16" */
            char         static_text[SKIN_TEXT_MAX];    /**< Shown when no binding */
        } label;

        /** Fields specific to type == SKIN_WIDGET_RECT */
        struct {
            skin_color_t bg_color;
            skin_color_t border_color;
            uint8_t      border_width;
            uint8_t      radius;
        } rect;

        /** Fields specific to type == SKIN_WIDGET_IMAGE */
        struct {
            char src[SKIN_ASSET_PATH_MAX]; /**< Relative path to .bin image */
        } image;
    };
} skin_widget_desc_t;

/* ── Screen descriptor ─────────────────────────────────────────────────── */

typedef struct {
    char               name[SKIN_NAME_MAX];
    skin_color_t       bg_color;
    skin_widget_desc_t widgets[SKIN_MAX_WIDGETS_DESC];
    uint8_t            widget_count;
} skin_screen_desc_t;

/* ── Top-level skin descriptor ─────────────────────────────────────────── */

typedef struct {
    char               name[SKIN_NAME_MAX];
    uint32_t           schema_version;
    uint16_t           res_w;
    uint16_t           res_h;
    skin_screen_desc_t screens[SKIN_MAX_SCREENS_DESC];
    uint8_t            screen_count;
} skin_desc_t;

#ifdef __cplusplus
}
#endif

#endif /* SKIN_TYPES_H */
