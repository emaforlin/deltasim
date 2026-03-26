#ifndef RENDER_ENGINE_H
#define RENDER_ENGINE_H

#include "lvgl.h"
#include "telemetry_protocol.h"

#define RENDER_MAX_TEXT_LEN 16
#define RENDER_MAX_BINDINGS 16

typedef bool (*render_fmt_fn_t)(const telemetry_dashboard_t *dash, char *buf,
								size_t buf_len);
typedef struct {
	lv_obj_t *target;
	render_fmt_fn_t formatter;
	char cache[RENDER_MAX_TEXT_LEN];

} render_binding_t;

typedef struct {
	render_binding_t bindings[RENDER_MAX_BINDINGS];
	size_t count;
} render_engine_t;

void render_engine_init(render_engine_t *engine);

void render_engine_bind(render_engine_t *engine, lv_obj_t *target,
						render_fmt_fn_t formatter);

void render_engine_update(render_engine_t *engine,
						  const telemetry_dashboard_t *dash);

#endif /* RENDER_ENGINE_H */