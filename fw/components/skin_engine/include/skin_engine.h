/**
 * @file skin_engine.h
 * @brief Public API for the skin_engine component.
 *
 * Compiles on both ESP-IDF and desktop (simulation) builds.
 * Platform-specific helpers (heap_caps, FreeRTOS) are resolved via
 * esp_compat.h on the desktop side.
 */

#ifndef SKIN_ENGINE_H
#define SKIN_ENGINE_H

#include <stdbool.h>
#include <stdint.h>

#include "render_engine.h"
#include "skin_types.h"

#ifdef ESP_PLATFORM
#include "esp_err.h"
#else
#include "esp_compat.h"
#endif
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ── Capacity constants ────────────────────────────────────────────────── */

#define SKIN_MAX_ASSETS 16
#define SKIN_MAX_SCREENS 4

/* ── Firmware asset runtime ────────────────────────────────────────────────
 *
 * Extends the host-safe skin_asset_t (path + type, defined in skin_types.h)
 * with LVGL-specific runtime data that only exists on the target firmware.
 */
typedef struct {
	skin_asset_t base; /**< Path + type — shared with host */
	void *psram_buf;   /**< PSRAM allocation              */
	size_t size;	   /**< Allocation size in bytes      */
	union {
		const lv_font_t *font;
		lv_image_dsc_t img_dsc;
	};
} skin_asset_runtime_t;

/* ── Engine context ────────────────────────────────────────────────────── */

typedef struct {
	render_engine_t *render; /**< Borrowed; not owned           */
	char skin_dir[128];		 /**< e.g. /sdcard/skins/default    */
	lv_obj_t *screens[SKIN_MAX_SCREENS];
	uint8_t screen_count;
	uint8_t active_screen;
	skin_asset_runtime_t assets[SKIN_MAX_ASSETS];
	uint8_t asset_count;
	skin_desc_t *desc; /**< Parsed descriptor between load phases */
	bool loaded;
	bool fallback_active;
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
esp_err_t skin_engine_init(skin_engine_t *engine, render_engine_t *render, const char *skin_dir);

/**
 * @brief Parse skin.json and load assets from SD into PSRAM.
 *
 * No LVGL dependency — safe to call before lvgl_port_init().
 * Stores the parsed descriptor in engine->desc for the build phase.
 *
 * @return ESP_OK on success.
 */
esp_err_t skin_engine_load_assets(skin_engine_t *engine);

/**
 * @brief Build LVGL widgets from previously loaded assets and load the screen.
 *
 * Must be called after lvgl_port_init() and a successful
 * skin_engine_load_assets(). Caller must hold the LVGL lock.
 *
 * @return ESP_OK on success.
 */
esp_err_t skin_engine_build_ui(skin_engine_t *engine);

/**
 * @brief Convenience wrapper: calls load_assets + build_ui in sequence.
 *
 * @return ESP_OK on success.
 */
esp_err_t skin_engine_load(skin_engine_t *engine);

/**
 * @brief Tear the skin down: bindings, LVGL objects and PSRAM asset buffers.
 *
 * Tears down innermost-out, so nothing outlives what it points at: the render
 * engine's binding table and the debug overlay's per-index state are reset
 * first, then the screens are deleted (LV_EVENT_DELETE frees each widget's
 * user_data config), and only then are the fonts and image buffers released.
 *
 * Safe to call on a partially-loaded or already-unloaded engine.
 *
 * @note The caller must always hold the LVGL lock: this resets the render
 *       bindings, deletes the screens, and destroys the fonts built from the
 *       assets. The one caller that cannot take the lock — the rollback in
 *       skin_engine_load_assets(), which runs before lvgl_port_init() — does
 *       not call this at all; it releases the asset buffers directly, which is
 *       why the contract here needs no exception.
 *
 * @param engine  The engine context to unload.
 */
void skin_engine_unload(skin_engine_t *engine);

/**
 * @brief Display a specific screen.
 *
 * @param engine  The engine context.
 * @param screen_index  The index of the screen to display.
 */
void skin_engine_show_screen(skin_engine_t *engine, uint8_t screen_index);

/**
 * @brief Retrieve a loaded image descriptor by its relative path ID.
 *
 * @param engine  The engine context.
 * @param path    The relative path to the image asset.
 * @return Pointer to the LVGL image descriptor, or NULL if not found.
 */
const lv_image_dsc_t *skin_engine_get_image(skin_engine_t *engine, const char *path);

/**
 * @brief Retrieve a loaded font by its relative path ID.
 *
 * @param engine  The engine context.
 * @param path    The relative path to the font asset.
 * @return Pointer to the LVGL font, or NULL if not found.
 */
const lv_font_t *skin_engine_get_font(skin_engine_t *engine, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* SKIN_ENGINE_H */