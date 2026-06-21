#include "include/render_formatters.h"
#include "telemetry_protocol.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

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

bool fmt_int16(const void *d, const void *ctx, char *buf, size_t len) {
	size_t offset = (size_t)ctx;
	int16_t val = *(const int16_t *)((const uint8_t *)d + offset);
	snprintf(buf, len, "%d", val);
	return true;
}

bool fmt_uint32(const void *d, const void *ctx, char *buf, size_t len) {
	size_t offset = (size_t)ctx;
	uint32_t val = *(const uint32_t *)((const uint8_t *)d + offset);
	snprintf(buf, len, "%u", (unsigned)val);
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

/* ── Binding lookup table ────────────────────────────────────────────────
 * Maps skin JSON binding keys to the telemetry packet type, formatter,
 * and field offset required by render_engine_bind().
 *
 * Reference: telemetry_protocol.h struct definitions.                    */

static const render_binding_entry_t binding_table[] = {
	/* powertrain.* → TELEM_PKT_POWERTRAIN */
	{"powertrain.rpm",          TELEM_PKT_POWERTRAIN, fmt_uint16, offsetof(telemetry_powertrain_t, rpm)},
	{"powertrain.gear",         TELEM_PKT_POWERTRAIN, fmt_gear,   0},
	{"powertrain.speed_kph",    TELEM_PKT_POWERTRAIN, fmt_float0, offsetof(telemetry_powertrain_t, speed_kph)},
	{"powertrain.fuel_kg",      TELEM_PKT_POWERTRAIN, fmt_float1, offsetof(telemetry_powertrain_t, fuel_kg)},
	{"powertrain.water_temp_c", TELEM_PKT_POWERTRAIN, fmt_float1, offsetof(telemetry_powertrain_t, water_temp_c)},
	{"powertrain.throttle_pct", TELEM_PKT_POWERTRAIN, fmt_uint8,  offsetof(telemetry_powertrain_t, throttle_pct)},
	{"powertrain.brake_pct",    TELEM_PKT_POWERTRAIN, fmt_uint8,  offsetof(telemetry_powertrain_t, brake_pct)},
	{"powertrain.clutch_pct",   TELEM_PKT_POWERTRAIN, fmt_uint8,  offsetof(telemetry_powertrain_t, clutch_pct)},

	/* session.* → TELEM_PKT_SESSION */
	{"session.current_lap_time_ms", TELEM_PKT_SESSION, fmt_uint32, offsetof(telemetry_session_t, current_lap_time_ms)},
	{"session.best_lap_time_ms",    TELEM_PKT_SESSION, fmt_uint32, offsetof(telemetry_session_t, best_lap_time_ms)},
	{"session.last_lap_time_ms",    TELEM_PKT_SESSION, fmt_uint32, offsetof(telemetry_session_t, last_lap_time_ms)},
	{"session.current_lap",         TELEM_PKT_SESSION, fmt_uint16, offsetof(telemetry_session_t, current_lap)},
	{"session.total_laps",          TELEM_PKT_SESSION, fmt_uint16, offsetof(telemetry_session_t, total_laps)},
	{"session.position",            TELEM_PKT_SESSION, fmt_int16,  offsetof(telemetry_session_t, position)},
	{"session.total_cars",          TELEM_PKT_SESSION, fmt_int16,  offsetof(telemetry_session_t, total_cars)},
	{"session.track_status",        TELEM_PKT_SESSION, fmt_uint8,  offsetof(telemetry_session_t, track_status)},

	/* electronics.* → TELEM_PKT_ELECTRONICS */
	{"electronics.abs_level",   TELEM_PKT_ELECTRONICS, fmt_uint8, offsetof(telemetry_electronics_t, abs_level)},
	{"electronics.tc_level",    TELEM_PKT_ELECTRONICS, fmt_uint8, offsetof(telemetry_electronics_t, tc_level)},
	{"electronics.engine_map",  TELEM_PKT_ELECTRONICS, fmt_uint8, offsetof(telemetry_electronics_t, engine_map)},
	{"electronics.flags",       TELEM_PKT_ELECTRONICS, fmt_uint8, offsetof(telemetry_electronics_t, flags)},
};

#define BINDING_TABLE_SIZE (sizeof(binding_table) / sizeof(binding_table[0]))

const render_binding_entry_t *render_binding_lookup(const char *key) {
	if (!key) {
		return NULL;
	}
	for (size_t i = 0; i < BINDING_TABLE_SIZE; i++) {
		if (strcmp(key, binding_table[i].key) == 0) {
			return &binding_table[i];
		}
	}
	return NULL;
}