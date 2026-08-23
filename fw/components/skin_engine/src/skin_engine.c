#include "skin_engine.h"
#include "render_engine.h"
#include "skin_assets.h"
#include "skin_builder.h"
#include "skin_parser.h"
#include "skin_types.h"
#include <dirent.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl_port.h"
#else
#include "esp_compat.h"
#endif

static const char *TAG = "SKIN_ENGINE";

esp_err_t skin_engine_init(skin_engine_t *engine, render_engine_t *render, const char *skin_dir) {
	if (!engine || !render || !skin_dir) {
		return ESP_ERR_INVALID_ARG;
	}
	memset(engine, 0, sizeof(*engine));
	engine->render = render;
	strncpy(engine->skin_dir, skin_dir, sizeof(engine->skin_dir) - 1);
	return ESP_OK;
}

/* Release just the PSRAM asset buffers and any fonts built from them.
 *
 * Split out of skin_engine_unload() because the asset-load rollback path needs
 * exactly this and nothing more: it runs before any UI exists -- and, in
 * firmware, before lvgl_port_init() -- so the binding reset and the widget
 * deletion that bracket this step there would be both pointless and impossible
 * to take the LVGL lock for. No font has been built at that point either
 * (skin_engine_build_ui() creates them), so the lv_binfont_destroy() inside
 * skin_asset_free() is unreachable on that path. */
static void release_assets(skin_engine_t *engine) {
	for (uint8_t i = 0; i < engine->asset_count; i++) {
		skin_asset_free(&engine->assets[i]);
	}
	engine->asset_count = 0;
}

void skin_engine_unload(skin_engine_t *engine) {
	if (!engine) {
		return;
	}
	/* Teardown runs innermost-out: every consumer of a resource is detached
	 * before the resource itself is released.
	 *
	 * 1. bindings and the debug overlay point at widgets,
	 * 2. widgets point at fonts and image buffers,
	 * 3. the asset buffers are the resources.
	 *
	 * Releasing (3) first — as this function used to — destroys a font while
	 * labels still carry it in their style and frees buffers that live
	 * img_dsc.data pointers still reference, so any refresh landing in between
	 * draws from freed memory. On ESP32 that is a real window: the LVGL timer
	 * task runs on the other core. */

	/* 1. Detach the consumers. Pure memset, no LVGL calls — which is what
	 * keeps the pre-lvgl_port_init() rollback path (skin_engine_load_assets)
	 * safe. Also clears the debug screen registry and the overlay's
	 * per-binding-index state. */
	render_engine_reset_bindings(engine->render);

	/* 2. Delete the widgets. LV_EVENT_DELETE fires per object, so the configs
	 * attached with skin_bind_user_data() are freed here rather than leaked.
	 * Guarded on screen_count so the rollback path makes zero LVGL calls: the
	 * caller only has to hold the LVGL lock when screens actually exist. */
	for (uint8_t i = 0; i < engine->screen_count; i++) {
		if (engine->screens[i]) {
			lv_obj_delete(engine->screens[i]);
			engine->screens[i] = NULL;
		}
	}

	/* 3. Release the assets, now that no widget references them. */
	release_assets(engine);

	engine->active_screen = 0;
	engine->screen_count = 0;
	engine->loaded = false;
	if (engine->desc) {
		free(engine->desc);
		engine->desc = NULL;
	}

	/* fallback_active is cleared here so that a subsequent successful
	 * skin_engine_load() starts from a clean state; it is set to true by the
	 * (not-yet-implemented) fallback path when a built-in default skin is
	 * activated instead of the user skin. */
	engine->fallback_active = false;
	ESP_LOGI(TAG, "Engine unloaded; all assets freed");
}

/**
 * @brief Register a unique asset path in the engine's registry.
 *
 * If @p path already appears in the registry the existing index is returned
 * and no new entry is created.  Returns -1 when the registry is full.
 */
static int engine_ensure_asset(skin_engine_t *engine, const char *path, skin_asset_type_t type) {
	if (!path || path[0] == '\0') {
		return -1;
	}
	ESP_LOGI(TAG, "Ensuring asset '%s'", path);

	/* Build a temporary skin_asset_t array for the host-testable lookup */
	skin_asset_t bases[SKIN_MAX_ASSETS];
	for (uint8_t i = 0; i < engine->asset_count; i++) {
		bases[i] = engine->assets[i].base;
	}

	int idx = skin_asset_find(bases, engine->asset_count, path);
	if (idx >= 0) {
		return idx; /* already loaded – deduplicated */
	}

	if (engine->asset_count >= SKIN_MAX_ASSETS) {
		ESP_LOGW(TAG, "Asset registry full; dropping '%s'", path);
		return -1;
	}

	esp_err_t err = skin_asset_load(engine->skin_dir, path, type, &engine->assets[engine->asset_count]);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "Failed to load asset '%s': 0x%x", path, err);
		return -1;
	}
	ESP_LOGD(TAG, "Asset loaded: %s", path);

	int new_idx = (int)engine->asset_count;
	engine->asset_count++;
	return new_idx;
}

esp_err_t skin_engine_load_assets(skin_engine_t *engine) {
	if (!engine) {
		return ESP_ERR_INVALID_ARG;
	}

	/* Build path to skin.json */
	char json_path[256];
	snprintf(json_path, sizeof(json_path), "%s/skin.json", engine->skin_dir);

	/* Diagnostic: log whether the directory and file are reachable */
	struct stat st;
	ESP_LOGI(TAG, "Skin dir OK: %s", engine->skin_dir);

	if (stat(json_path, &st) != 0) {
		ESP_LOGE(TAG, "Skin file not found: %s", json_path);
		return ESP_ERR_NOT_FOUND;
	}
	ESP_LOGI(TAG, "Skin file OK (size: %ld): %s", (long)st.st_size, json_path);

	/* Read file into heap buffer */
	FILE *f = fopen(json_path, "r");
	if (!f) {
		ESP_LOGE(TAG, "Cannot open %s (errno: %d)", json_path, errno);
		return ESP_ERR_NOT_FOUND;
	}

	fseek(f, 0, SEEK_END);
	long fsize = ftell(f);
	fseek(f, 0, SEEK_SET);

	if (fsize <= 0) {
		fclose(f);
		return ESP_ERR_INVALID_SIZE;
	}

	char *json_buf = (char *)malloc((size_t)(fsize + 1));
	if (!json_buf) {
		fclose(f);
		return ESP_ERR_NO_MEM;
	}

	size_t nread = fread(json_buf, 1, (size_t)fsize, f);
	fclose(f);
	json_buf[nread] = '\0';

	/* Parse JSON */
	skin_desc_t *desc = (skin_desc_t *)malloc(sizeof(skin_desc_t));
	if (!desc) {
		free(json_buf);
		return ESP_ERR_NO_MEM;
	}

	int parse_ret = skin_json_parse(json_buf, desc);
	free(json_buf);

	if (parse_ret != SKIN_PARSE_OK) {
		ESP_LOGE(TAG, "skin.json parse error: %d", parse_ret);
		free(desc);
		return ESP_FAIL;
	}

	ESP_LOGI(TAG, "Parsed skin '%s': %u screen(s)", desc->name, desc->screen_count);

	/* Scan widgets and load unique assets into PSRAM. */
	esp_err_t asset_err = ESP_OK;
	for (uint8_t si = 0; si < desc->screen_count && asset_err == ESP_OK; si++) {
		const skin_screen_desc_t *sc = &desc->screens[si];
		for (uint8_t wi = 0; wi < sc->widget_count && asset_err == ESP_OK; wi++) {
			const skin_widget_desc_t *w = &sc->widgets[wi];
			if (w->type == SKIN_WIDGET_TYPE_LABEL && w->label.font_id[0] != '\0') {
				if (engine_ensure_asset(engine, w->label.font_id, SKIN_ASSET_FONT) < 0) {
					asset_err = ESP_FAIL;
				}
			} else if (w->type == SKIN_WIDGET_TYPE_IMAGE && w->image.src[0] != '\0') {
				if (engine_ensure_asset(engine, w->image.src, SKIN_ASSET_IMAGE) < 0) {
					asset_err = ESP_FAIL;
				}
			}
		}
	}

	if (asset_err != ESP_OK) {
		ESP_LOGE(TAG, "Asset load failed; rolling back");
		free(desc);
		/* Only the asset buffers exist yet, and LVGL is not initialised on the
		 * firmware path -- so release those directly rather than going through
		 * skin_engine_unload(), which touches LVGL and needs its lock held. */
		release_assets(engine);
		return asset_err;
	}

	engine->desc = desc;
	ESP_LOGI(TAG, "Assets loaded: %u asset(s) in PSRAM", engine->asset_count);
	return ESP_OK;
}

esp_err_t skin_engine_build_ui(skin_engine_t *engine) {
	if (!engine || !engine->desc) {
		return ESP_ERR_INVALID_STATE;
	}

	for (uint8_t i = 0; i < engine->asset_count; i++) {
		if (engine->assets[i].base.type == SKIN_ASSET_FONT && engine->assets[i].font == NULL &&
			engine->assets[i].psram_buf != NULL) {
			engine->assets[i].font = lv_binfont_create_from_buffer(engine->assets[i].psram_buf, engine->assets[i].size);
			if (!engine->assets[i].font) {
				ESP_LOGE(TAG, "Font init failed for '%s'", engine->assets[i].base.path);
			} else {
				heap_caps_free(engine->assets[i].psram_buf);
				engine->assets[i].psram_buf = NULL;
				engine->assets[i].size = 0;
			}
#ifdef ESP_PLATFORM
			vTaskDelay(pdMS_TO_TICKS(1));
#endif
		}
	}

	if (!skin_builder_build_ui(engine, engine->desc)) {
		ESP_LOGE(TAG, "Failed to build UI widgets");
		free(engine->desc);
		engine->desc = NULL;
		skin_engine_unload(engine);
		return ESP_FAIL;
	}
	skin_engine_show_screen(engine, engine->active_screen);

	free(engine->desc);
	engine->desc = NULL;

	engine->loaded = true;
	ESP_LOGI(TAG, "Skin UI built and loaded");
	return ESP_OK;
}

esp_err_t skin_engine_load(skin_engine_t *engine) {
	esp_err_t err = skin_engine_load_assets(engine);
	if (err != ESP_OK) {
		return err;
	}
#ifdef ESP_PLATFORM
	lvgl_port_lock(-1);
#endif
	err = skin_engine_build_ui(engine);
#ifdef ESP_PLATFORM
	lvgl_port_unlock();
#endif
	return err;
}

void skin_engine_show_screen(skin_engine_t *engine, uint8_t screen_index) {
	if (!engine || screen_index >= engine->screen_count) {
		return;
	}
	lv_screen_load(engine->screens[screen_index]);
	engine->active_screen = screen_index;
}

const lv_image_dsc_t *skin_engine_get_image(skin_engine_t *engine, const char *path) {
	if (!engine || !path) {
		return NULL;
	}
	for (uint8_t i = 0; i < engine->asset_count; i++) {
		if (engine->assets[i].base.type == SKIN_ASSET_IMAGE &&
			strncmp(engine->assets[i].base.path, path, SKIN_ASSET_PATH_LEN) == 0) {

			/* Lazy instantiate image descriptor if needed */
			if (engine->assets[i].img_dsc.data == NULL && engine->assets[i].psram_buf != NULL) {
				memcpy(&engine->assets[i].img_dsc.header, engine->assets[i].psram_buf, SKIN_IMAGE_HEADER_SIZE);
				engine->assets[i].img_dsc.data = (const uint8_t *)engine->assets[i].psram_buf + SKIN_IMAGE_HEADER_SIZE;
				engine->assets[i].img_dsc.data_size = engine->assets[i].size - SKIN_IMAGE_HEADER_SIZE;
			}
			return &engine->assets[i].img_dsc;
		}
	}
	return NULL;
}

const lv_font_t *skin_engine_get_font(skin_engine_t *engine, const char *path) {
	if (!engine || !path) {
		return NULL;
	}
	for (uint8_t i = 0; i < engine->asset_count; i++) {
		if (engine->assets[i].base.type == SKIN_ASSET_FONT &&
			strncmp(engine->assets[i].base.path, path, SKIN_ASSET_PATH_LEN) == 0) {
			return engine->assets[i].font;
		}
	}
	return NULL;
}
