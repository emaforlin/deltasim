#ifndef SKIN_ENGINE_H
#define SKIN_ENGINE_H

#include "esp_err.h"
#include "render_engine.h"
#include <stdbool.h>

typedef struct {
	render_engine_t *render; // borrowed pointer - not owned
	char skin_dir[128];		 // absolute path
	bool loaded;
} skin_engine_t;

esp_err_t skin_engine_init(skin_engine_t *engine, render_engine_t *render,
						   const char *skin_dir);

esp_err_t skin_engine_load(skin_engine_t *engine);

#endif /* SKIN_ENGINE_H */