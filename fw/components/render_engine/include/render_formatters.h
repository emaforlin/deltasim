#ifndef RENDER_FORMATTERS_H
#define RENDER_FORMATTERS_H

#include <stdbool.h>
#include <stddef.h>

/* ── Generic formatters (reusable via offsetof) ──
 * ctx = (const void *)(size_t)offsetof(struct, field)
 *
 * Example usage:
 *   render_engine_bind(&engine, target, TELEM_PKT_POWERTRAIN,
 *       fmt_uint8, (const void *)offsetof(telemetry_powertrain_t,
 * throttle_pct), update_lv_label);
 */
bool fmt_uint8(const void *d, const void *ctx, char *buf, size_t len);
bool fmt_uint16(const void *d, const void *ctx, char *buf, size_t len);
bool fmt_uint32(const void *d, const void *ctx, char *buf, size_t len);
bool fmt_int16(const void *d, const void *ctx, char *buf, size_t len);
bool fmt_float0(const void *d, const void *ctx, char *buf, size_t len);
bool fmt_float1(const void *d, const void *ctx, char *buf, size_t len);

/* ── Specialized formatters (ctx ignored) ── */
bool fmt_gear(const void *d, const void *ctx, char *buf, size_t len);

#endif /* RENDER_FORMATTERS_H */
