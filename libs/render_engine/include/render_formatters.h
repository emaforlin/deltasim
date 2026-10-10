#ifndef RENDER_FORMATTERS_H
#define RENDER_FORMATTERS_H

#include "render_engine.h"
#include <stdbool.h>
#include <stddef.h>

/* ── Generic formatters (reusable via offsetof) ──
 * ctx = (const void *)(size_t)offsetof(struct, field)
 *
 * Example usage:
 *   render_engine_bind(&engine, target, TELEM_PKT_POWERTRAIN,
 *       fmt_uint8, (const void *)offsetof(telemetry_powertrain_t,
 * throttle_pct), update_lv_label, "powertrain.throttle_pct");
 */
bool fmt_uint8(const void *d, const void *ctx, char *buf, size_t len);
bool fmt_uint16(const void *d, const void *ctx, char *buf, size_t len);
bool fmt_int16(const void *d, const void *ctx, char *buf, size_t len);
bool fmt_uint32(const void *d, const void *ctx, char *buf, size_t len);
bool fmt_float0(const void *d, const void *ctx, char *buf, size_t len);
bool fmt_float1(const void *d, const void *ctx, char *buf, size_t len);
bool fmt_float2(const void *d, const void *ctx, char *buf, size_t len);
bool fmt_string(const void *d, const void *ctx, char *buf, size_t len);

/* ── Specialized formatters (ctx ignored) ── */
bool fmt_gear(const void *d, const void *ctx, char *buf, size_t len);
bool fmt_time(const void *d, const void *ctx, char *buf, size_t len);
bool fmt_delta_time(const void *d, const void *ctx, char *buf, size_t len);

/* ── Binding lookup table ────────────────────────────────────────────────
 * Maps a skin binding key (e.g. "powertrain.rpm") to the packet type,
 * formatter function, and field offset needed by render_engine_bind().  */

typedef struct {
	const char *key;
	telemetry_packet_type_t packet_type;
	render_fmt_fn_t formatter;
	size_t field_offset;
} render_binding_entry_t;

const render_binding_entry_t *render_binding_lookup(const char *key);

#endif /* RENDER_FORMATTERS_H */
