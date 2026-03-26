#ifndef RENDER_FORMATTERS_H
#define RENDER_FORMATTERS_H

#include "telemetry_protocol.h"
#include <stdbool.h>
#include <stddef.h>

/* ── Formatter functions ── */
bool fmt_rpm(const telemetry_dashboard_t *d, char *buf, size_t len);
bool fmt_speed(const telemetry_dashboard_t *d, char *buf, size_t len);
bool fmt_gear(const telemetry_dashboard_t *d, char *buf, size_t len);
bool fmt_throttle(const telemetry_dashboard_t *d, char *buf, size_t len);
bool fmt_brake(const telemetry_dashboard_t *d, char *buf, size_t len);
bool fmt_clutch(const telemetry_dashboard_t *d, char *buf, size_t len);
bool fmt_fuel(const telemetry_dashboard_t *d, char *buf, size_t len);

#endif /* RENDER_FORMATTERS_H */
