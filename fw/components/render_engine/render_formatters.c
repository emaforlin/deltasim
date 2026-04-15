#include "include/render_formatters.h"
#include "telemetry_protocol.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* ── Generic formatters ──────────────────────────────────────────────────
 * ctx carries the byte-offset of the target field within the struct.
 * Cast: (size_t)ctx → offset, then read the value at (base + offset).    */

bool fmt_uint8(const void *d, const void *ctx, char *buf, size_t len) {
	size_t offset = (size_t)ctx;
	uint8_t val = *(const uint8_t *)((const uint8_t *)d + offset);
	snprintf(buf, len, "%u", val);
	return true;
}

bool fmt_uint16(const void *d, const void *ctx, char *buf, size_t len) {
	size_t offset = (size_t)ctx;
	uint16_t val = *(const uint16_t *)((const uint8_t *)d + offset);
	snprintf(buf, len, "%u", val);
	return true;
}

bool fmt_uint32(const void *d, const void *ctx, char *buf, size_t len) {
	size_t offset = (size_t)ctx;
	uint32_t val = *(const uint32_t *)((const uint8_t *)d + offset);
	snprintf(buf, len, "%lu", (unsigned long)val);
	return true;
}

bool fmt_int16(const void *d, const void *ctx, char *buf, size_t len) {
	size_t offset = (size_t)ctx;
	int16_t val = *(const int16_t *)((const uint8_t *)d + offset);
	snprintf(buf, len, "%d", val);
	return true;
}

bool fmt_float0(const void *d, const void *ctx, char *buf, size_t len) {
	size_t offset = (size_t)ctx;
	float val = *(const float *)((const uint8_t *)d + offset);
	snprintf(buf, len, "%d", (int)val);
	return true;
}

bool fmt_float1(const void *d, const void *ctx, char *buf, size_t len) {
	size_t offset = (size_t)ctx;
	float val = *(const float *)((const uint8_t *)d + offset);
	snprintf(buf, len, "%.1f", val);
	return true;
}

/* ── Specialized formatters (ctx is ignored) ───────────────────────────── */

bool fmt_gear(const void *d, const void *ctx, char *buf, size_t len) {
	(void)ctx;
	const telemetry_powertrain_t *p = (const telemetry_powertrain_t *)d;
	if (p->gear == -1) {
		snprintf(buf, len, "R");
	} else if (p->gear == 0) {
		snprintf(buf, len, "N");
	} else {
		snprintf(buf, len, "%d", p->gear);
	}
	return true;
}