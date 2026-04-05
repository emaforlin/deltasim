#ifndef RENDER_FORMATTERS_H
#define RENDER_FORMATTERS_H

#include <stdbool.h>
#include <stddef.h>

/* ── Powertrain formatter functions ── */
bool fmt_rpm(const void *d, char *buf, size_t len);
bool fmt_speed(const void *d, char *buf, size_t len);
bool fmt_gear(const void *d, char *buf, size_t len);
bool fmt_throttle(const void *d, char *buf, size_t len);
bool fmt_brake(const void *d, char *buf, size_t len);
bool fmt_clutch(const void *d, char *buf, size_t len);
bool fmt_fuel(const void *d, char *buf, size_t len);

#endif /* RENDER_FORMATTERS_H */

