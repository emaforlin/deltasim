#include "skin_engine.h"
#include "esp_log.h"
#include "render_engine.h"
#include "skin_types.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef CONFIG_SPIRAM
#include "esp_heap_caps.h"
#else
/* Desktop / simulation builds: fall back to plain malloc */
static inline void *heap_caps_malloc(size_t s, uint32_t caps) {
	(void)caps;
	return malloc(s);
}
#define MALLOC_CAP_SPIRAM 0
#endif

static const char *TAG = "SKIN_ENGINE";

esp_err_t skin_engine_init(skin_engine_t *engine, render_engine_t *render,
						   const char *skin_dir) {
	if (!engine || !render || !skin_dir) {
		return ESP_ERR_INVALID_ARG;
	}
	memset(engine, 0, sizeof(*engine));
	engine->render = render;
	strncpy(engine->skin_dir, skin_dir, sizeof(engine->skin_dir) - 1);
	return ESP_OK;
}

esp_err_t skin_engine_load(skin_engine_t *engine) {
	if (!engine)
		return ESP_ERR_INVALID_ARG;

	/* Build path to skin.json */
	char json_path[256];
	snprintf(json_path, sizeof(json_path), "%s/skin.json", engine->skin_dir);

	/* Read file into heap buffer */
	FILE *f = fopen(json_path, "r");
	if (!f) {
		ESP_LOGE(TAG, "Cannot open %s", json_path);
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

	/* Parse JSON*/
	skin_desc_t *desc = (skin_desc_t *)malloc(sizeof(skin_desc_t));
	if (!desc) {
		free(json_buf);
		return ESP_ERR_NO_MEM;
	}
	return ESP_OK;
}
