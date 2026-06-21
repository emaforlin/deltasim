#include "render_engine.h"
#include "telemetry_consumer.h"
#include <string.h>

void render_engine_init(render_engine_t *engine) {
	engine->count = 0;
	memset(engine->bindings, 0, sizeof(engine->bindings));
}

void render_engine_bind(render_engine_t *engine, render_target_t target,
						telemetry_packet_type_t packet_type,
						render_fmt_fn_t formatter, const void *ctx,
						update_cb_t update_cb) {
	render_binding_t b = {.target = target,
						  .formatter = formatter,
						  .update_cb = update_cb,
						  .ctx = ctx,
						  .packet_type = packet_type,
						  .cache = {0}};

	if (engine->count < RENDER_MAX_BINDINGS) {
		engine->bindings[engine->count] = b;
		engine->count++;
	}
}

void render_engine_update(render_engine_t *engine,
						  telemetry_packet_type_t packet_type,
						  const void *data) {

	char tmp[RENDER_MAX_TEXT_LEN];

	for (size_t i = 0; i < engine->count; i++) {
		render_binding_t *b = &engine->bindings[i];

		if (b->packet_type != packet_type) {
			continue;
		}

		if (!b->formatter(data, b->ctx, tmp, sizeof(tmp))) {
			continue;
		}

		if (strcmp(tmp, b->cache) != 0) {
			if (b->update_cb) {
				b->update_cb(b->target, tmp);
			}
			size_t cache_size = sizeof(b->cache);
			size_t max_copy = cache_size > 0 ? cache_size - 1 : 0;
			if (max_copy > sizeof(tmp) - 1) {
				max_copy = sizeof(tmp) - 1;
			}
			size_t len = strnlen(tmp, max_copy);
			if (cache_size > 0) {
				memcpy(b->cache, tmp, len);
				b->cache[len] = '\0';
			}
		}
	}
}

int render_engine_poll_telemetry(render_engine_t *engine) {
	int updated = 0;

	if (telemetry_consumer_has_new_dashboard()) {
		telemetry_powertrain_t pt;
		if (telemetry_consumer_get_powertrain(&pt)) {
			render_engine_update(engine, TELEM_PKT_POWERTRAIN, &pt);
			updated++;
		}

		telemetry_electronics_t el;
		if (telemetry_consumer_get_electronics(&el)) {
			render_engine_update(engine, TELEM_PKT_ELECTRONICS, &el);
			updated++;
		}
	}

	if (telemetry_consumer_has_new_timing()) {
		telemetry_session_t ses;
		if (telemetry_consumer_get_session(&ses)) {
			render_engine_update(engine, TELEM_PKT_SESSION, &ses);
			updated++;
		}
	}

	return updated;
}

