#ifndef SKIN_ENGINE_H
#define SKIN_ENGINE_H

#include "cJSON.h"
#include "esp_err.h"
#include "render_engine.h"
#include <lvgl.h>
#include <stdbool.h>
#include <stdint.h>

#define SKIN_MAX_ASSETS 16
#define SKIN_MAX_SCREENS 4
#define SKIN_MAX_WIDGETS 64
#define SKIN_ASSET_PATH_LEN 64
#define SKIN_SCHEMA_VERSION "v0.1"

typedef enum {
	SKIN_ASSET_FONT = 1,
	SKIN_ASSET_IMAGE = 2,
} skin_asset_type_t;

typedef struct {
	char path[SKIN_ASSET_PATH_LEN]; /* Relative path as key           */
	void *psram_buf;				/* PSRAM allocation               */
	size_t size;					/* Allocation size in bytes        */
	skin_asset_type_t type;			/* SKIN_ASSET_FONT or _IMAGE      */
	union {
		const lv_font_t *font;
		lv_image_dsc_t img_dsc;
	};
} skin_asset_t;

typedef struct {
	render_engine_t *render; /* Borrowed pointer — not owned    */
	char skin_dir[128];		 /* Absolute path, e.g. /sdcard/skins/dark */
	lv_obj_t *screens[SKIN_MAX_SCREENS];
	uint8_t screen_count;
	skin_asset_t assets[SKIN_MAX_ASSETS];
	uint8_t asset_count;
	bool loaded;
	bool fallback_active;
} skin_engine_t;

/**
 * @brief Helper functions
 */
esp_err_t read_json_file(const char *dir, char **buf_out);
esp_err_t parse_and_validate_schema(const char *buf, cJSON **root_out);

/**
 * @brief Parse fonts from a cJSON object helper.
 * @return ESP_OK on success; non-OK on any failure (resources freed
 *         automatically).
 */
esp_err_t load_font_assets(skin_engine_t *engine, cJSON *parent_obj);

/**
 * @brief Initialize the skin engine context.
 *        Does not read files or create LVGL objects.
 */
esp_err_t skin_engine_init(skin_engine_t *engine, render_engine_t *render,
						   const char *skin_dir);

/**
 * @brief Parse skin.json, load assets, create LVGL widgets, register bindings.
 * @return ESP_OK on success; non-OK on any failure (resources freed
 *         automatically).
 */
esp_err_t skin_engine_load(skin_engine_t *engine);

/**
 * @brief Tear down the loaded skin: delete LVGL objects, clear bindings,
 *        free PSRAM.
 */
esp_err_t skin_engine_unload(skin_engine_t *engine);

/**
 * @brief Convenience: unload current skin, change skin_dir, load new skin.
 *        Falls back to fallback skin on failure.
 */
esp_err_t skin_engine_switch(skin_engine_t *engine, const char *new_skin_dir);

/**
 * @brief Activate the compiled-in fallback skin.
 *        Safe to call even when no skin is loaded.
 */
void skin_engine_fallback(skin_engine_t *engine);

/**
 * @brief Switch the active screen within the current skin (multi-screen).
 */
esp_err_t skin_engine_show_screen(skin_engine_t *engine, uint8_t index);

#endif /* SKIN_ENGINE_H */