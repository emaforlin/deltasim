#include "skin_assets.h"
#include <string.h>

bool skin_font_magic_valid(const uint8_t *buf, size_t len) {
	if (buf == NULL || len < SKIN_FONT_HEADER_SIZE) {
		return false;
	}

	/* LVGL 9 binfont starts with 4-byte length, then 'h' 'e' 'a' 'd' */
	return (buf[4] == SKIN_FONT_MAGIC_0 && buf[5] == SKIN_FONT_MAGIC_1 && buf[6] == SKIN_FONT_MAGIC_2 &&
			buf[7] == SKIN_FONT_MAGIC_3);
}

bool skin_image_magic_valid(const uint8_t *buf, size_t len) {
	if (buf == NULL || len < SKIN_IMAGE_HEADER_SIZE) {
		return false;
	}

	return (buf[0] == SKIN_IMAGE_MAGIC);
}

bool skin_image_read_dims(const uint8_t *buf, size_t len, uint16_t *w_out, uint16_t *h_out) {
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

/* The image color formats a skin may ship. A format joins by adding it here
 * and naming it in skin_image_cf_name(). */
static const uint8_t k_allowed_image_cf[] = {SKIN_IMAGE_CF_RGB565, SKIN_IMAGE_CF_RGB565A8};
#define ALLOWED_IMAGE_CF_COUNT (sizeof(k_allowed_image_cf) / sizeof(k_allowed_image_cf[0]))

static uint16_t read_u16_le(const uint8_t *p) { return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8)); }

/* Pixel bytes the header of a validated image declares: the color plane, plus
 * the alpha plane of an RGB565A8, which LVGL reads as stride / 2 bytes per row
 * (lv_draw_buf.c). 64-bit: the sum can pass 4 GiB, and size_t is 32 bits on
 * the ESP32-S3. */
static uint64_t image_data_size(const uint8_t *hdr) {
	const uint64_t h = read_u16_le(&hdr[6]);
	const uint64_t stride = read_u16_le(&hdr[8]);
	uint64_t size = stride * h;
	if (hdr[1] == SKIN_IMAGE_CF_RGB565A8) {
		size += (stride / 2U) * h;
	}
	return size;
}

bool skin_image_cf_allowed(uint8_t cf) {
	for (size_t i = 0; i < ALLOWED_IMAGE_CF_COUNT; i++) {
		if (k_allowed_image_cf[i] == cf) {
			return true;
		}
	}
	return false;
}

const char *skin_image_cf_name(uint8_t cf) {
	switch (cf) {
	case SKIN_IMAGE_CF_RGB565:
		return "RGB565";
	case SKIN_IMAGE_CF_RGB565A8:
		return "RGB565A8";
	default:
		return "unknown";
	}
}

skin_image_check_t skin_image_header_check(const uint8_t *buf, size_t len) {
	if (!skin_image_magic_valid(buf, len)) {
		return SKIN_IMAGE_ERR_HEADER;
	}
	if (!skin_image_cf_allowed(buf[1])) {
		return SKIN_IMAGE_ERR_CF;
	}
	if ((read_u16_le(&buf[2]) & SKIN_IMAGE_FLAG_COMPRESSED) != 0U) {
		return SKIN_IMAGE_ERR_COMPRESSED;
	}
	/* Both allowed formats carry 2 bytes per pixel in their color plane. */
	if ((uint32_t)read_u16_le(&buf[8]) < 2U * (uint32_t)read_u16_le(&buf[4])) {
		return SKIN_IMAGE_ERR_HEADER;
	}
	if ((uint64_t)(len - SKIN_IMAGE_HEADER_SIZE) < image_data_size(buf)) {
		return SKIN_IMAGE_ERR_TRUNCATED;
	}
	return SKIN_IMAGE_OK;
}

int skin_asset_find(const skin_asset_t *assets, size_t count, const char *path) {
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

/* "RGB565 0x12, RGB565A8 0x14": the allowlist as the refusal log shows it. */
static void format_allowed_cf(char *out, size_t size) {
	size_t used = 0;
	out[0] = '\0';
	for (size_t i = 0; i < ALLOWED_IMAGE_CF_COUNT && used < size; i++) {
		const uint8_t cf = k_allowed_image_cf[i];
		int n = snprintf(out + used, size - used, "%s%s 0x%02X", i ? ", " : "", skin_image_cf_name(cf), (unsigned)cf);
		if (n < 0) {
			break;
		}
		used += (size_t)n;
	}
}

/* Log why an image header was refused and pick the error the load returns:
 * the error screen's reason comes from skin_engine_load_error_str(). */
static esp_err_t refuse_image(skin_image_check_t check, const uint8_t *hdr, size_t len, const char *full_path) {
	char allowed[64];
	switch (check) {
	case SKIN_IMAGE_ERR_CF:
		format_allowed_cf(allowed, sizeof(allowed));
		ESP_LOGE(TAG, "Unsupported image color format 0x%02X in '%s' (allowed: %s)", (unsigned)hdr[1], full_path,
				 allowed);
		return ESP_ERR_NOT_SUPPORTED;
	case SKIN_IMAGE_ERR_COMPRESSED:
		ESP_LOGE(TAG, "Compressed image '%s' (flags 0x%04X): RLE/LZ4 decoders are not built in", full_path,
				 (unsigned)read_u16_le(&hdr[2]));
		return ESP_ERR_NOT_SUPPORTED;
	case SKIN_IMAGE_ERR_TRUNCATED:
		ESP_LOGE(TAG, "Truncated image '%s': %zu bytes of pixel data, header needs %llu", full_path,
				 len - SKIN_IMAGE_HEADER_SIZE, (unsigned long long)image_data_size(hdr));
		return ESP_ERR_INVALID_SIZE;
	default:
		ESP_LOGE(TAG, "Invalid image header in '%s'", full_path);
		return ESP_ERR_INVALID_ARG;
	}
}

esp_err_t skin_asset_load(const char *skin_dir, const char *rel_path, skin_asset_type_t type,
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
	size_t min_size = (type == SKIN_ASSET_FONT) ? SKIN_FONT_HEADER_SIZE : SKIN_IMAGE_HEADER_SIZE;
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
	ESP_LOGI(TAG, "Allocated %zu bytes in PSRAM for '%s'", (size_t)fsize, rel_path);

	size_t nread = fread(buf, 1, (size_t)fsize, f);
	fclose(f);

	if (nread != (size_t)fsize) {
		ESP_LOGE(TAG, "Short read: got %zu of %ld bytes for '%s'", nread, fsize, full_path);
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
		skin_image_check_t check = skin_image_header_check((const uint8_t *)buf, nread);
		if (check != SKIN_IMAGE_OK) {
			esp_err_t err = refuse_image(check, (const uint8_t *)buf, nread, full_path);
			heap_caps_free(buf);
			return err;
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

	if (type == SKIN_ASSET_IMAGE) {
		const uint8_t *hdr = (const uint8_t *)buf;
		ESP_LOGI(TAG, "Loaded image '%s' %ux%u %s (%zu bytes)", rel_path, (unsigned)read_u16_le(&hdr[4]),
				 (unsigned)read_u16_le(&hdr[6]), skin_image_cf_name(hdr[1]), (size_t)fsize);
	} else {
		ESP_LOGI(TAG, "Loaded asset '%s' (%zu bytes) into PSRAM", rel_path, (size_t)fsize);
	}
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
		ESP_LOGI(TAG, "Freeing asset '%s' (%zu bytes)", runtime->base.path, runtime->size);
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
	case ESP_ERR_NOT_SUPPORTED:
		return "unsupported image format";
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
