#include "skin_engine.h"
#include "components/sd/sd.h"
#include "esp_err.h"
#include "render_engine.h"
#include <stdbool.h>
#include <string.h>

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

esp_err_t skin_engine_init(skin_engine_t *engine, render_engine_t *render,
						   const char *skin_dir) {

	if (engine == NULL || render == NULL || skin_dir == NULL) {
		return ESP_ERR_INVALID_ARG;
	}
	engine->loaded = false;

	engine->render = render;
	strncpy(engine->skin_dir, skin_dir, sizeof(engine->skin_dir) - 1);
	engine->skin_dir[sizeof(engine->skin_dir) - 1] = '\0';
	engine->loaded = true;

	return ESP_OK;
}

esp_err_t skin_engine_load(skin_engine_t *engine) {
	if (engine == NULL || engine->render == NULL) {
		return ESP_ERR_INVALID_ARG;
	}

	if (engine->loaded == true) {
		// TODO: add an unload function
		return ESP_ERR_INVALID_STATE;
	}

	// open <skin_dir>/skin.json

	// read the file into an intermal heap buffer

	// parse json with cjson
}

void skin_engine_process_state(skin_engine_t *engine) {
	switch (ctx.state) {
	case IDLE:
		engine->loaded = false;
	case READING_JSON:
		break;
	case PARSING_JSON:
		break;
	case LOADING_ASSETS:
		break;
	case BUILDING_UI:
		break;
	case LOADED:
		break;
	case ERROR:
		break;
	}
}