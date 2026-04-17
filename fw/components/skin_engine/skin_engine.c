#include "skin_engine.h"
#include "cJSON.h"
#include "esp_err.h"
#include "esp_log.h"
#include "render_engine.h"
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

#define SKIN_JSON_FILENAME "skin.json"
#define SKIN_MAX_PATH 192
#define SKIN_FONT_MAGIC 0x4C564746u /* "LVGF" */
#define SKIN_IMG_MAGIC 0x4C564749u	/* "LVGI" */
#define SKIN_IMG_HEADER_SIZE 8
#define SKIN_IMG_WARN_SIZE (2u * 1024u * 1024u) /* 2 MB */

/* ── Loader state machine ────────────────────────────────────────────── */

typedef enum {
	IDLE,
	READING_JSON,
	PARSING_JSON,
	LOADING_ASSETS,
	BUILDING_UI,
	LOADED,
	ERROR
} loader_state_t;

typedef struct {
	loader_state_t state;
} loader_ctx_t;

static loader_ctx_t ctx;

/* ═════════════════════════════════════════════════════════════════════════
 * skin_engine_init (FR-1)
 * ═══════════════════════════════════════════════════════════════════════ */

esp_err_t skin_engine_init(skin_engine_t *engine, render_engine_t *render,
						   const char *skin_dir) {

	if (engine == NULL || render == NULL || skin_dir == NULL) {
		return ESP_ERR_INVALID_ARG;
	}
	memset(engine, 0, sizeof(skin_engine_t));
	engine->loaded = false;
	engine->fallback_active = false;
	engine->screen_count = 0;
	engine->asset_count = 0;

	engine->render = render;
	strncpy(engine->skin_dir, skin_dir, sizeof(engine->skin_dir) - 1);
	engine->skin_dir[sizeof(engine->skin_dir) - 1] = '\0';

	return ESP_OK;
}

/* ═════════════════════════════════════════════════════════════════════════
 * Internal helper functions
 * ═══════════════════════════════════════════════════════════════════════ */

esp_err_t read_json_file(const char *dir, char **buf_out) {
	char json_path[SKIN_MAX_PATH];
	snprintf(json_path, sizeof(json_path), "%s/%s", dir, SKIN_JSON_FILENAME);
	FILE *f = fopen(json_path, "r");
	if (f == NULL) {
		ESP_LOGE(TAG, "Failed to open skin.json");
		return ESP_ERR_NOT_FOUND;
	}

	// get file size
	fseek(f, 0, SEEK_END);
	size_t fsize = ftell(f);
	fseek(f, 0, SEEK_SET);

	// read file
	char *buf = malloc(fsize + 1);
	if (buf == NULL) {
		ESP_LOGE(TAG, "failed to allocate file buffer");
		fclose(f);
		return ESP_ERR_NO_MEM;
	}

	size_t read = fread(buf, 1, fsize, f);
	fclose(f);
	if (read != fsize) {
		ESP_LOGE(TAG, "file short read %zu %zu", read, fsize);
		free(buf);
		return ESP_ERR_INVALID_SIZE;
	}

	buf[fsize] = '\0';
	*buf_out = buf;
	return ESP_OK;
}

esp_err_t parse_and_validate_schema(const char *buf, cJSON **root_out) {
	cJSON *root = cJSON_Parse(buf);
	if (root == NULL) {
		ESP_LOGE(TAG, "failed to parse skin.json");
		return ESP_ERR_INVALID_ARG;
	}

	// validate schema version
	cJSON *version = cJSON_GetObjectItemCaseSensitive(root, "schema_version");
	if (version == NULL || !cJSON_IsString(version)) {
		ESP_LOGE(TAG, "invalid schema version");
		cJSON_Delete(root);
		return ESP_ERR_INVALID_ARG;
	}

	if (strcmp(version->valuestring, SKIN_SCHEMA_VERSION) != 0) {
		ESP_LOGE(TAG, "unsupported skin version");
		cJSON_Delete(root);
		return ESP_ERR_INVALID_VERSION;
	}

	*root_out = root;
	return ESP_OK;
}

/* ═════════════════════════════════════════════════════════════════════════
 * skin_engine_load — Full state machine (FR-2)
 * ═══════════════════════════════════════════════════════════════════════ */

esp_err_t skin_engine_load(skin_engine_t *engine) {
	esp_err_t ret = ESP_OK;
	char *buf = NULL;
	cJSON *root = NULL;

	if (engine == NULL || engine->skin_dir[0] == '\0') {
		ret = ESP_ERR_INVALID_ARG;
		goto ERROR;
	}

	if (engine->loaded) {
		return ESP_ERR_INVALID_STATE;
	}

	// Start reading
	ctx.state = READING_JSON;
	ret = read_json_file(engine->skin_dir, &buf);
	if (ret != ESP_OK) {
		goto ERROR;
	}

	ctx.state = PARSING_JSON;
	ret = parse_and_validate_schema(buf, &root);
	if (ret != ESP_OK) {
		goto ERROR;
	}

	ctx.state = LOADING_ASSETS;
	ret = load_font_assets(engine, root);
	if (ret != ESP_OK) {
		goto ERROR;
	}

	// Error path
ERROR:
	// if (ret != ESP_OK) {
	// 	if (root)
	// 		cJSON_Delete(root);
	// 	if (buf)
	// 		free(buf);
	// }
	engine->loaded = false;
	return ret;
}
