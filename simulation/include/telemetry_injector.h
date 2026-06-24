#ifndef TELEMETRY_INJECTOR_H
#define TELEMETRY_INJECTOR_H

typedef struct {
	const char *serial_port;
} injector_args_t;

void *telemetry_thread(void *arg);

#endif /* TELEMETRY_INJECTOR_H */
