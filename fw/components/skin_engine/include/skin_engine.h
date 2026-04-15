/**
 * @file skin_engine.h
 * @brief Public API for the skin_engine ESP-IDF component.
 *
 * This header is compiled only under ESP-IDF (it uses esp_err_t, lv_obj_t,
 * and heap_caps_malloc).  Unit-testable logic lives in the sub-modules:
 *   skin_color.h, skin_assets.h, skin_binding.h, skin_parser.h.
 */

#ifndef SKIN_ENGINE_H
#define SKIN_ENGINE_H

#include "esp_err.h"
#include "render_engine.h"
#include "lvgl.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ── Capacity constants ────────────────────────────────────────────────── */

#define SKIN_MAX_ASSETS    16
#define SKIN_MAX_SCREENS    4
#define SKIN_ASSET_PATH_LEN 64

/* ── Asset types ───────────────────────────────────────────────────────── */

typedef enum {
    SKIN_ASSET_FONT  = 1,
    SKIN_ASSET_IMAGE = 2,
} skin_asset_type_t;

/* ── Loaded asset entry ────────────────────────────────────────────────── */

typedef struct {
    char              path[SKIN_ASSET_PATH_LEN]; /**< Relative path (registry key) */
    void             *psram_buf;                 /**< PSRAM allocation             */
    size_t            size;                      /**< Allocation size in bytes     */
    skin_asset_type_t type;
    union {
        const lv_font_t *font;
        lv_image_dsc_t   img_dsc;
    };
} skin_asset_t;

/* ── Engine context ────────────────────────────────────────────────────── */

typedef struct {
    render_engine_t *render;                   /**< Borrowed; not owned           */
    char             skin_dir[128];            /**< e.g. /sdcard/skins/default    */
    lv_obj_t        *screens[SKIN_MAX_SCREENS];
    uint8_t          screen_count;
    skin_asset_t     assets[SKIN_MAX_ASSETS];
    uint8_t          asset_count;
    bool             loaded;
    bool             fallback_active;
} skin_engine_t;

/* ── Public API ────────────────────────────────────────────────────────── */

/**
 * @brief Initialise the engine context.
 *
 * Does not read any files or create LVGL objects.  Safe to call before
 * lvgl_port_init() has returned.
 *
 * @param engine    Pre-allocated context struct.
 * @param render    Pointer to the caller's render_engine_t (not copied).
 * @param skin_dir  Absolute path to the skin directory on the SD card,
 *                  e.g. "/sdcard/skins/default".
 * @return ESP_OK always (argument validation only).
 */
esp_err_t skin_engine_init(skin_engine_t *engine,
                           render_engine_t *render,
                           const char *skin_dir);

/**
 * @brief Parse skin.json, load assets, create LVGL widgets, register bindings.
 *
 * File I/O is performed outside the LVGL lock; widget creation and binding
 * registration happen inside lvgl_port_lock(-1).
 *
 * On any error the function frees all partially-allocated resources and
 * returns a non-OK code; the caller should then invoke skin_engine_fallback().
 *
 * @return ESP_OK on success.
 */
esp_err_t skin_engine_load(skin_engine_t *engine);

/**
 * @brief Tear down the active skin.
 *
 * Deletes all LVGL objects (lv_obj_del), resets render bindings
 * (render_engine_init), and frees all PSRAM asset allocations.
 *
 * @return ESP_OK on success.
 *         ESP_ERR_INVALID_STATE if no skin is loaded.
 */
esp_err_t skin_engine_unload(skin_engine_t *engine);

/**
 * @brief Unload the current skin and load a different one.
 *
 * Equivalent to skin_engine_unload() + skin_engine_load() with a new
 * skin_dir.  Automatically calls skin_engine_fallback() if load fails.
 *
 * @param new_skin_dir  Absolute path to the new skin directory.
 * @return ESP_OK on success; non-OK if the new skin failed to load (fallback
 *         will have been activated).
 */
esp_err_t skin_engine_switch(skin_engine_t *engine, const char *new_skin_dir);

/**
 * @brief Activate the compiled-in fallback skin (ui_Bench1).
 *
 * Safe to call even when no skin is loaded (e.g. SD card absent at boot).
 * Does NOT access the SD card.
 */
void skin_engine_fallback(skin_engine_t *engine);

/**
 * @brief Switch the active LVGL screen within the current skin.
 *
 * Acquires lvgl_port_lock, calls lv_scr_load(screens[index]), then unlocks.
 *
 * @param index  Zero-based screen index; must be < engine->screen_count.
 * @return ESP_OK on success.
 *         ESP_ERR_INVALID_ARG if index is out of range or engine is not loaded.
 */
esp_err_t skin_engine_show_screen(skin_engine_t *engine, uint8_t index);

#ifdef __cplusplus
}
#endif

#endif /* SKIN_ENGINE_H */
