#include "render_engine.h"
#include <stdio.h>
#include <string.h>

void render_engine_init(render_engine_t *engine) {
	engine->count = 0;
	memset(engine->bindings, 0, sizeof(engine->bindings));
}

void render_engine_bind(render_engine_t *engine, lv_obj_t *target,
						render_fmt_fn_t formatter) {
	render_binding_t b = {.target = target, .formatter = formatter, .cache = {0}};

	if (engine->count < RENDER_MAX_BINDINGS) {
		engine->bindings[engine->count] = b;
		engine->count++;
	}
}

void render_engine_update(render_engine_t *engine,
						  const telemetry_dashboard_t *dash) {

	char tmp[RENDER_MAX_TEXT_LEN];

	for (size_t i = 0; i < engine->count; i++) {
		render_binding_t *b = &engine->bindings[i];

		if (!b->formatter(dash, tmp, sizeof(tmp))) {
			continue;
		}

		if (strcmp(tmp, b->cache) != 0) {
			lv_label_set_text(b->target, tmp);
			memcpy(b->cache, tmp, sizeof(b->cache));
		}
	}
}
