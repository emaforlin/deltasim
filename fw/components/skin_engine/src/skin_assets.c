#include "skin_assets.h"
#include <string.h>

bool skin_font_magic_valid(const uint8_t *buf, size_t len) {
	if (buf == NULL || len < SKIN_FONT_HEADER_SIZE) {
		return false;
	}

	return (buf[0] == SKIN_FONT_MAGIC_0 && buf[1] == SKIN_FONT_MAGIC_1 &&
			buf[2] == SKIN_FONT_MAGIC_2 && buf[3] == SKIN_FONT_MAGIC_3);
}

bool skin_image_magic_valid(const uint8_t *buf, size_t len) {
	if (buf == NULL || len < SKIN_IMAGE_HEADER_SIZE) {
		return false;
	}

	return (buf[0] == SKIN_IMAGE_MAGIC_0 && buf[1] == SKIN_IMAGE_MAGIC_1 &&
			buf[2] == SKIN_IMAGE_MAGIC_2 && buf[3] == SKIN_IMAGE_MAGIC_3);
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
		ESP_LOGE(TAG, "Short read: got %zu of %ld bytes for '%s'", nread,
				 fsize, full_path);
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
	} else {
		if (!skin_image_magic_valid((const uint8_t *)buf, nread)) {
			ESP_LOGE(TAG, "Invalid image magic in '%s'", full_path);
			heap_caps_free(buf);
			return ESP_ERR_INVALID_ARG;
		}

		/* Populate image descriptor; pixel data follows the 8-byte header */
		uint16_t w = 0, h = 0;
		skin_image_read_dims((const uint8_t *)buf, nread, &w, &h);
		runtime->img_dsc.header.w      = w;
		runtime->img_dsc.header.h      = h;
		runtime->img_dsc.data          = (const uint8_t *)buf + SKIN_IMAGE_HEADER_SIZE;
		runtime->img_dsc.data_size     = nread - SKIN_IMAGE_HEADER_SIZE;
	}

	runtime->psram_buf       = buf;
	runtime->size            = (size_t)fsize;
	strncpy(runtime->base.path, rel_path, sizeof(runtime->base.path) - 1);
	runtime->base.path[sizeof(runtime->base.path) - 1] = '\0';
	runtime->base.type       = type;

	ESP_LOGI(TAG, "Loaded asset '%s' (%zu bytes) into PSRAM", rel_path,
			 (size_t)fsize);
	return ESP_OK;
}

void skin_asset_free(skin_asset_runtime_t *runtime) {
	if (!runtime || !runtime->psram_buf) {
		return;
	}
	ESP_LOGI(TAG, "Freeing asset '%s' (%zu bytes)", runtime->base.path,
			 runtime->size);
	heap_caps_free(runtime->psram_buf);
	runtime->psram_buf = NULL;
	runtime->size      = 0;
}

#endif /* ESP_PLATFORM */
