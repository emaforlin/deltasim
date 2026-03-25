#include "telemetry_protocol.h"
#include <stdbool.h>
#include <stdio.h>

bool fmt_rpm(const telemetry_dashboard_t *d, char *buf, size_t len) {
	snprintf(buf, len, "%d", d->rpm);
	return true;
}
