#ifndef RENDER_FORMATTERS_H
#define RENDER_FORMATTERS_H

#include "telemetry_protocol.h"
#include <stdbool.h>

/* ── Formatter functions ── */
bool fmt_rpm(const telemetry_dashboard_t *d, char *buf, size_t len);

#endif /* FORMATTERS_H */
