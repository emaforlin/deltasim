#ifndef RENDER_FORMATTERS_H
#define RENDER_FORMATTERS_H

#include "render_engine.h"
#include <stdbool.h>
#include <stddef.h>

/* ── Placeholders ──
 * What a binding shows when its field carries the wire's "no value"
 * (TELEM_*_NONE in telemetry_protocol.h). Fixed here, not per skin. A bar,
 * indicator or led_strip reads either one as 0. */
#define FMT_TEXT_NONE "--"
#define FMT_TIME_NONE "-:--.---"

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
bool fmt_float0(const void *d, const void *ctx, char *buf, size_t len); /* non-finite: FMT_TEXT_NONE */
bool fmt_float1(const void *d, const void *ctx, char *buf, size_t len); /* non-finite: FMT_TEXT_NONE */
bool fmt_float2(const void *d, const void *ctx, char *buf, size_t len); /* non-finite: FMT_TEXT_NONE */
bool fmt_string(const void *d, const void *ctx, char *buf, size_t len);
bool fmt_count(const void *d, const void *ctx, char *buf, size_t len); /* uint16, TELEM_COUNT_NONE: FMT_TEXT_NONE */
bool fmt_enum(const void *d, const void *ctx, char *buf, size_t len);  /* uint8, TELEM_ENUM_NONE: FMT_TEXT_NONE */

/* ── Specialized formatters (ctx ignored) ── */
bool fmt_gear(const void *d, const void *ctx, char *buf, size_t len);
bool fmt_time(const void *d, const void *ctx, char *buf, size_t len); /* none or > 24 h: FMT_TIME_NONE */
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
