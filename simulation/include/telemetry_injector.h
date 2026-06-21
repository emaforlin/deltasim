#ifndef TELEMETRY_INJECTOR_H
#define TELEMETRY_INJECTOR_H

#include "render_engine.h"

typedef struct {
	const char *serial_port;
	render_engine_t *render;
} injector_args_t;

void *telemetry_thread(void *arg);

#endif /* TELEMETRY_INJECTOR_H */
