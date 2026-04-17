#include "cJSON.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "skin_engine.h"
#include <lvgl.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

static const char *TAG = "SKIN_PARSER";

// retrieve the font assets and add it to the asset registry (IMPORTANT: this
// DOES NOT load the asset to memory)
esp_err_t load_font_assets(skin_engine_t *engine, cJSON *parent_obj) {
	cJSON *fonts = cJSON_GetObjectItemCaseSensitive(parent_obj, "fonts");
	if (fonts == NULL) {
		ESP_LOGW(TAG, "fonts not found, default fonts will be used");
		return ESP_OK;
	}

	if (!cJSON_IsArray(fonts)) {
		ESP_LOGE(TAG, "invalid fonts");
		return ESP_ERR_INVALID_ARG;
	}

	cJSON *elem = NULL;

	cJSON_ArrayForEach(elem, fonts) {
		if (!cJSON_IsObject(elem)) {
			ESP_LOGE(TAG, "invalid font");
			return ESP_ERR_INVALID_ARG;
		}
		cJSON *id = cJSON_GetObjectItemCaseSensitive(elem, "id");
		if (id == NULL || !cJSON_IsString(id)) {
			ESP_LOGE(TAG, "invalid font id");
			return ESP_ERR_INVALID_ARG;
		}
		cJSON *path = cJSON_GetObjectItemCaseSensitive(elem, "path");
		if (path == NULL || !cJSON_IsString(path)) {
			ESP_LOGE(TAG, "invalid font path");
			return ESP_ERR_INVALID_ARG;
		}

		// dedup font
		bool exists = false;
		for (uint8_t i = 0; i < engine->asset_count; i++) {
			if (engine->assets[i].type == SKIN_ASSET_FONT &&
				strcmp(engine->assets[i].path, path->valuestring) == 0) {
				ESP_LOGW(TAG, "duplicate font %s", path->valuestring);
				exists = true;
				break;
			}
		}

		if (exists) {
			continue;
		}

		if (engine->asset_count >= SKIN_MAX_ASSETS) {
			ESP_LOGE(TAG, "too many assets");
			return ESP_ERR_NO_MEM;
		}

		char full_path[256];
		snprintf(full_path, sizeof(full_path), "%s/%s", engine->skin_dir,
				 path->valuestring);

		FILE *f = fopen(full_path, "rb");
		if (f == NULL) {
			ESP_LOGE(TAG, "failed to open font %s", full_path);
			return ESP_ERR_NOT_FOUND;
		}

		size_t asset_size = 0;
		fseek(f, 0, SEEK_END);
		asset_size = ftell(f);
		fseek(f, 0, SEEK_SET);
		fclose(f);

		// allocate PSRAM buffer
		uint8_t *asset_buf = heap_caps_malloc(asset_size, MALLOC_CAP_SPIRAM);
		if (asset_buf == NULL) {
			ESP_LOGE(TAG, "failed to allocate PSRAM buffer");
			return ESP_ERR_NO_MEM;
		}

		// read file into PSRAM buffer
		size_t read = fread(asset_buf, 1, asset_size, f);
		fclose(f);
		if (read != asset_size) {
			ESP_LOGE(TAG, "file short read %zu %zu", read, asset_size);
			free(asset_buf);
			return ESP_ERR_INVALID_SIZE;
		}

		// build lv_font
		lv_font_t *font = lv_binfont_create_from_buffer(asset_buf, asset_size);
		if (font == NULL) {
			ESP_LOGE(TAG, "failed to load font");
			free(asset_buf);
			return ESP_ERR_INVALID_ARG;
		}

		// build asset and add it to engine
		skin_asset_t asset = {
			.type = SKIN_ASSET_FONT,
			.size = asset_size,
			.psram_buf = asset_buf,
			.font = font,
		};

		strncpy(asset.path, path->valuestring, sizeof(asset.path) - 1);
		asset.path[sizeof(asset.path) - 1] = '\0';

		engine->assets[engine->asset_count] = asset;
		engine->asset_count++;
	}

	return ESP_OK;
}