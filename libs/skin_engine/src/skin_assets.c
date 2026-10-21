#include "skin_assets.h"
#include <string.h>

bool skin_font_magic_valid(const uint8_t *buf, size_t len) {
	if (buf == NULL || len < SKIN_FONT_HEADER_SIZE) {
		return false;
	}

	/* LVGL 9 binfont starts with 4-byte length, then 'h' 'e' 'a' 'd' */
	return (buf[4] == SKIN_FONT_MAGIC_0 && buf[5] == SKIN_FONT_MAGIC_1 &&
			buf[6] == SKIN_FONT_MAGIC_2 && buf[7] == SKIN_FONT_MAGIC_3);
}

bool skin_image_magic_valid(const uint8_t *buf, size_t len) {
	if (buf == NULL || len < SKIN_IMAGE_HEADER_SIZE) {
		return false;
	}

	return (buf[0] == SKIN_IMAGE_MAGIC);
}

bool skin_image_read_dims(const uint8_t *buf, size_t len, uint16_t *w_out,
						  uint16_t *h_out) {
	if (buf == NULL || len < SKIN_IMAGE_HEADER_SIZE) {
		return false;
	}

	if (w_out == NULL || h_out == NULL) {
		return false;
	}

	if (!skin_image_magic_valid(buf, len)) {
		return false;
	}

	/* Little-endian: byte[4] is LSB, byte[5] is MSB */
	*w_out = (uint16_t)((uint16_t)buf[4] | ((uint16_t)buf[5] << 8));
	*h_out = (uint16_t)((uint16_t)buf[6] | ((uint16_t)buf[7] << 8));

	return true;
}

int skin_asset_find(const skin_asset_t *assets, size_t count,
					const char *path) {
	if (!assets || !path || count == 0) {
		return -1;
	}

	for (size_t i = 0; i < count; i++) {
		if (strncmp(assets[i].path, path, SKIN_ASSET_PATH_LEN) == 0) {
			return (int)i;
		}
	}

	return -1;
}

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#else
#include "esp_compat.h"
#endif
#include <stdio.h>

static const char *TAG = "SKIN_ASSETS";

esp_err_t skin_asset_load(const char *skin_dir, const char *rel_path,
						  skin_asset_type_t type,
						  skin_asset_runtime_t *runtime) {
	if (!skin_dir || !rel_path || !runtime) {
		return ESP_ERR_INVALID_ARG;
	}

	/* Build full path */
	char full_path[256];
	snprintf(full_path, sizeof(full_path), "%s/%s", skin_dir, rel_path);

	FILE *f = fopen(full_path, "rb");
	if (!f) {
		ESP_LOGE(TAG, "Cannot open asset: %s", full_path);
		return ESP_ERR_NOT_FOUND;
	}

	fseek(f, 0, SEEK_END);
	long fsize = ftell(f);
	fseek(f, 0, SEEK_SET);

	/* Size validation */
	size_t min_size = (type == SKIN_ASSET_FONT) ? SKIN_FONT_HEADER_SIZE
												: SKIN_IMAGE_HEADER_SIZE;
	if (fsize <= 0 || (size_t)fsize < min_size) {
		ESP_LOGE(TAG, "Asset too small (%ld bytes): %s", fsize, full_path);
		fclose(f);
		return ESP_ERR_INVALID_SIZE;
	}
	if ((size_t)fsize > SKIN_ASSET_MAX_SIZE) {
		ESP_LOGE(TAG, "Asset too large (%ld bytes): %s", fsize, full_path);
		fclose(f);
		return ESP_ERR_INVALID_SIZE;
	}

	/* Allocate PSRAM buffer */
	void *buf = heap_caps_malloc((size_t)fsize, MALLOC_CAP_SPIRAM);
	if (!buf) {
		ESP_LOGE(TAG, "PSRAM alloc failed for %zu bytes", (size_t)fsize);
		fclose(f);
		return ESP_ERR_NO_MEM;
	}
	ESP_LOGI(TAG, "Allocated %zu bytes in PSRAM for '%s'", (size_t)fsize,
			 rel_path);

	size_t nread = fread(buf, 1, (size_t)fsize, f);
	fclose(f);

	if (nread != (size_t)fsize) {
		ESP_LOGE(TAG, "Short read: got %zu of %ld bytes for '%s'", nread, fsize,
				 full_path);
		heap_caps_free(buf);
		return ESP_FAIL;
	}

	/* Validate magic header */
	if (type == SKIN_ASSET_FONT) {
		if (!skin_font_magic_valid((const uint8_t *)buf, nread)) {
			ESP_LOGE(TAG, "Invalid font magic in '%s'", full_path);
			heap_caps_free(buf);
			return ESP_ERR_INVALID_ARG;
		}
	} else if (type == SKIN_ASSET_IMAGE) {
		if (!skin_image_magic_valid((const uint8_t *)buf, nread)) {
			ESP_LOGE(TAG, "Invalid image magic in '%s'", full_path);
			heap_caps_free(buf);
			return ESP_ERR_INVALID_ARG;
		}
	}

	/* font and img_dsc share a union: clear it so a reused slot never inherits
	 * the previous asset's descriptor. */
	memset(&runtime->img_dsc, 0, sizeof(runtime->img_dsc));

	runtime->psram_buf = buf;
	runtime->size = (size_t)fsize;
	strncpy(runtime->base.path, rel_path, sizeof(runtime->base.path) - 1);
	runtime->base.path[sizeof(runtime->base.path) - 1] = '\0';
	runtime->base.type = type;

	ESP_LOGI(TAG, "Loaded asset '%s' (%zu bytes) into PSRAM", rel_path,
			 (size_t)fsize);
	return ESP_OK;
}

void skin_asset_free(skin_asset_runtime_t *runtime) {
	if (!runtime) {
		return;
	}

	if (runtime->base.type == SKIN_ASSET_FONT && runtime->font) {
		lv_binfont_destroy((lv_font_t *)runtime->font);
		runtime->font = NULL;
	}

	if (runtime->psram_buf) {
		ESP_LOGI(TAG, "Freeing asset '%s' (%zu bytes)", runtime->base.path,
				 runtime->size);
		heap_caps_free(runtime->psram_buf);
		runtime->psram_buf = NULL;
		runtime->size = 0;
	}

	/* font and img_dsc share a union, so this clears both -- the `font = NULL`
	 * above only covers the first pointer-sized word. It has to happen:
	 * img_dsc.data pointed into the buffer just released, and
	 * skin_engine_get_image() re-instantiates the descriptor only while
	 * img_dsc.data is NULL. A stale one would hand the next skin the previous
	 * skin's header and a pointer into freed PSRAM. */
	memset(&runtime->img_dsc, 0, sizeof(runtime->img_dsc));
}

/* Short reason for the error screen. The log already has the detail. */
const char *skin_engine_load_error_str(esp_err_t err) {
	switch (err) {
	case ESP_ERR_NOT_FOUND:
		return "missing file";
	case ESP_ERR_NO_MEM:
		return "out of memory or too many assets";
	case ESP_ERR_INVALID_SIZE:
		return "asset too small or too large";
	case ESP_ERR_INVALID_ARG:
		return "corrupt asset";
	default:
		return "load failed";
	}
}

/* skin_engine_stage() has its own codes for one file, so its own words: an
 * empty skin.json (ESP_ERR_INVALID_SIZE) is not an asset of the wrong size. */
const char *skin_engine_stage_error_str(esp_err_t err) {
	switch (err) {
	case ESP_ERR_NOT_FOUND:
		return "missing skin.json";
	case ESP_ERR_NO_MEM:
		return "out of memory";
	default:
		return "invalid skin.json";
	}
}
