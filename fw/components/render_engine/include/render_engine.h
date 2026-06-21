#ifndef RENDER_ENGINE_H
#define RENDER_ENGINE_H

#include "telemetry_protocol.h"
#include <stdbool.h>
#include <stddef.h>

#define RENDER_MAX_TEXT_LEN 16
#define RENDER_MAX_BINDINGS 64

typedef void *render_target_t;

typedef bool (*render_fmt_fn_t)(const void *data, const void *ctx, char *buf,
								size_t buf_len);
typedef void (*update_cb_t)(render_target_t target, const char *new_text);

typedef struct {
	render_target_t target;
	render_fmt_fn_t formatter;
	update_cb_t update_cb;
	const void *ctx;
	telemetry_packet_type_t packet_type;
	char cache[RENDER_MAX_TEXT_LEN];
} render_binding_t;

typedef struct {
	render_binding_t bindings[RENDER_MAX_BINDINGS];
	size_t count;
} render_engine_t;

void render_engine_init(render_engine_t *engine);

void render_engine_bind(render_engine_t *engine, render_target_t target,
						telemetry_packet_type_t packet_type,
						render_fmt_fn_t formatter, const void *ctx,
						update_cb_t update_cb);

void render_engine_update(render_engine_t *engine,
						  telemetry_packet_type_t packet_type,
						  const void *data);

#endif /* RENDER_ENGINE_H */