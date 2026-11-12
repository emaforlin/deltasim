#include "include/render_formatters.h"
#include "telemetry_protocol.h"
#include <math.h>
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

/* TELEM_FLOAT_NONE is NaN. Infinity is no more a reading, and the cast to int
 * in fmt_float0 is undefined for both, so any non-finite value is "no value". */
bool fmt_float0(const void *d, const void *ctx, char *buf, size_t len) {
	size_t offset = (size_t)ctx;
	float val = *(const float *)((const uint8_t *)d + offset);
	if (!isfinite(val)) {
		snprintf(buf, len, "%s", FMT_TEXT_NONE);
		return true;
	}
	snprintf(buf, len, "%d", (int)val);
	return true;
}

bool fmt_float1(const void *d, const void *ctx, char *buf, size_t len) {
	size_t offset = (size_t)ctx;
	float val = *(const float *)((const uint8_t *)d + offset);
	if (!isfinite(val)) {
		snprintf(buf, len, "%s", FMT_TEXT_NONE);
		return true;
	}
	snprintf(buf, len, "%.1f", val);
	return true;
}

bool fmt_float2(const void *d, const void *ctx, char *buf, size_t len) {
	size_t offset = (size_t)ctx;
	float val = *(const float *)((const uint8_t *)d + offset);
	if (!isfinite(val)) {
		snprintf(buf, len, "%s", FMT_TEXT_NONE);
		return true;
	}
	snprintf(buf, len, "%.2f", val);
	return true;
}

/* A count 0 cannot be a reading of: total_laps, where 0 is a timed session. */
bool fmt_count(const void *d, const void *ctx, char *buf, size_t len) {
	size_t offset = (size_t)ctx;
	uint16_t val = *(const uint16_t *)((const uint8_t *)d + offset);
	if (val == TELEM_COUNT_NONE) {
		snprintf(buf, len, "%s", FMT_TEXT_NONE);
		return true;
	}
	snprintf(buf, len, "%u", val);
	return true;
}

/* An enum index (tyre_compound, session_type), shown as its number. */
bool fmt_enum(const void *d, const void *ctx, char *buf, size_t len) {
	size_t offset = (size_t)ctx;
	uint8_t val = *(const uint8_t *)((const uint8_t *)d + offset);
	if (val == TELEM_ENUM_NONE) {
		snprintf(buf, len, "%s", FMT_TEXT_NONE);
		return true;
	}
	snprintf(buf, len, "%u", val);
	return true;
}

/* Reads a NUL-terminated string embedded inline in the struct at ctx offset. */
bool fmt_string(const void *d, const void *ctx, char *buf, size_t len) {
	size_t offset = (size_t)ctx;
	snprintf(buf, len, "%s", (const char *)((const uint8_t *)d + offset));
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

bool fmt_time(const void *d, const void *ctx, char *buf, size_t len) {
	size_t offset = (size_t)ctx;
	uint32_t ms = *(const uint32_t *)((const uint8_t *)d + offset);

	/* The upper bound is for .trec recordings and exporters older than the
	 * sentinels: they sent ACC's lap times raw, and ACC reports a lap it does
	 * not have yet as a time far longer than any lap. */
	if (ms == TELEM_TIME_NONE || ms > TELEM_TIME_MAX_MS) {
		snprintf(buf, len, "%s", FMT_TIME_NONE);
		return true;
	}

	uint32_t minutes = ms / 60000u;
	uint32_t seconds = (ms / 1000u) % 60u;
	uint32_t millis = ms % 1000u;

	snprintf(buf, len, "%0u:%02u.%03u", (unsigned)minutes, (unsigned)seconds, (unsigned)millis);
	return true;
}

/* Signed delta time in milliseconds → "+S.mmm" / "-S.mmm" (always shows sign). */
bool fmt_delta_time(const void *d, const void *ctx, char *buf, size_t len) {
	size_t offset = (size_t)ctx;
	int16_t ms = *(const int16_t *)((const uint8_t *)d + offset);

	char sign = (ms < 0) ? '-' : '+';
	uint32_t abs_ms = (ms < 0) ? (uint32_t)(-(int32_t)ms) : (uint32_t)ms;
	uint32_t seconds = abs_ms / 1000u;
	uint32_t millis = abs_ms % 1000u;

	snprintf(buf, len, "%c%u.%03u", sign, (unsigned)seconds, (unsigned)millis);
	return true;
}

/* ── Binding lookup table ────────────────────────────────────────────────
 * Maps skin JSON binding keys to the telemetry packet type, formatter,
 * and field offset required by render_engine_bind().
 *
 * Reference: telemetry_protocol.h struct definitions.                    */

static const render_binding_entry_t binding_table[] = {
	/* powertrain.* → TELEM_PKT_POWERTRAIN */
	{"powertrain.rpm", TELEM_PKT_POWERTRAIN, fmt_uint16, offsetof(telemetry_powertrain_t, rpm)},
	{"powertrain.gear", TELEM_PKT_POWERTRAIN, fmt_gear, offsetof(telemetry_powertrain_t, gear)},
	{"powertrain.speed_kph", TELEM_PKT_POWERTRAIN, fmt_float0, offsetof(telemetry_powertrain_t, speed)},
	{"powertrain.fuel_remaining", TELEM_PKT_POWERTRAIN, fmt_float1, offsetof(telemetry_powertrain_t, fuel_remaining)},
	{"powertrain.fuel_used", TELEM_PKT_POWERTRAIN, fmt_float1, offsetof(telemetry_powertrain_t, fuel_used)},
	{"powertrain.fuel_per_lap", TELEM_PKT_POWERTRAIN, fmt_float1, offsetof(telemetry_powertrain_t, fuel_per_lap)},
	{"powertrain.laps_remaining_on_fuel", TELEM_PKT_POWERTRAIN, fmt_float1,
	 offsetof(telemetry_powertrain_t, laps_remaining_on_fuel)},
	{"powertrain.water_temp_c", TELEM_PKT_POWERTRAIN, fmt_float1, offsetof(telemetry_powertrain_t, water_temp)},
	{"powertrain.oil_temp_c", TELEM_PKT_POWERTRAIN, fmt_float1, offsetof(telemetry_powertrain_t, oil_temp)},
	{"powertrain.throttle_pct", TELEM_PKT_POWERTRAIN, fmt_uint8, offsetof(telemetry_powertrain_t, throttle_pct)},
	{"powertrain.brake_pct", TELEM_PKT_POWERTRAIN, fmt_uint8, offsetof(telemetry_powertrain_t, brake_pct)},
	{"powertrain.clutch_pct", TELEM_PKT_POWERTRAIN, fmt_uint8, offsetof(telemetry_powertrain_t, clutch_pct)},

	/* session.* → TELEM_PKT_SESSION */
	{"session.delta_time", TELEM_PKT_SESSION, fmt_delta_time, offsetof(telemetry_session_t, delta_time_ms)},
	{"session.current_lap_time", TELEM_PKT_SESSION, fmt_time, offsetof(telemetry_session_t, current_lap_time_ms)},
	{"session.best_lap_time", TELEM_PKT_SESSION, fmt_time, offsetof(telemetry_session_t, best_lap_time_ms)},
	{"session.last_lap_time", TELEM_PKT_SESSION, fmt_time, offsetof(telemetry_session_t, last_lap_time_ms)},
	{"session.predicted_lap_time", TELEM_PKT_SESSION, fmt_time, offsetof(telemetry_session_t, predicted_lap_time_ms)},
	{"session.current_sector_time", TELEM_PKT_SESSION, fmt_time, offsetof(telemetry_session_t, current_sector_time_ms)},
	{"session.last_sector_time", TELEM_PKT_SESSION, fmt_time, offsetof(telemetry_session_t, last_sector_time_ms)},
	{"session.current_lap", TELEM_PKT_SESSION, fmt_uint16, offsetof(telemetry_session_t, current_lap)},
	{"session.total_laps", TELEM_PKT_SESSION, fmt_count, offsetof(telemetry_session_t, total_laps)},
	{"session.position", TELEM_PKT_SESSION, fmt_uint16, offsetof(telemetry_session_t, position)},
	{"session.total_cars", TELEM_PKT_SESSION, fmt_int16, offsetof(telemetry_session_t, total_cars)},

	/* electronics.* → TELEM_PKT_ELECTRONICS */
	{"electronics.abs_level", TELEM_PKT_ELECTRONICS, fmt_uint8, offsetof(telemetry_electronics_t, abs_level)},
	{"electronics.tc_level", TELEM_PKT_ELECTRONICS, fmt_uint8, offsetof(telemetry_electronics_t, tc_level)},
	{"electronics.tc_cut", TELEM_PKT_ELECTRONICS, fmt_uint8, offsetof(telemetry_electronics_t, tc_cut)},
	{"electronics.engine_map", TELEM_PKT_ELECTRONICS, fmt_uint8, offsetof(telemetry_electronics_t, engine_map)},
	{"electronics.flags", TELEM_PKT_ELECTRONICS, fmt_uint8, offsetof(telemetry_electronics_t, flags)},
	/* per-corner, in the tyres.* order: [0]=FL [1]=FR [2]=RL [3]=RR */
	{"electronics.brake_temp_fl", TELEM_PKT_ELECTRONICS, fmt_float1,
	 offsetof(telemetry_electronics_t, brake_temp) + 0 * sizeof(float)},
	{"electronics.brake_temp_fr", TELEM_PKT_ELECTRONICS, fmt_float1,
	 offsetof(telemetry_electronics_t, brake_temp) + 1 * sizeof(float)},
	{"electronics.brake_temp_rl", TELEM_PKT_ELECTRONICS, fmt_float1,
	 offsetof(telemetry_electronics_t, brake_temp) + 2 * sizeof(float)},
	{"electronics.brake_temp_rr", TELEM_PKT_ELECTRONICS, fmt_float1,
	 offsetof(telemetry_electronics_t, brake_temp) + 3 * sizeof(float)},

	/* tyres.* → TELEM_PKT_TYRES (per-corner arrays: [0]=FL [1]=FR [2]=RL [3]=RR) */
	{"tyres.temp_fl", TELEM_PKT_TYRES, fmt_float1, offsetof(telemetry_tyres_t, tyre_temp) + 0 * sizeof(float)},
	{"tyres.temp_fr", TELEM_PKT_TYRES, fmt_float1, offsetof(telemetry_tyres_t, tyre_temp) + 1 * sizeof(float)},
	{"tyres.temp_rl", TELEM_PKT_TYRES, fmt_float1, offsetof(telemetry_tyres_t, tyre_temp) + 2 * sizeof(float)},
	{"tyres.temp_rr", TELEM_PKT_TYRES, fmt_float1, offsetof(telemetry_tyres_t, tyre_temp) + 3 * sizeof(float)},
	{"tyres.pressure_fl", TELEM_PKT_TYRES, fmt_float1, offsetof(telemetry_tyres_t, tyre_pressure) + 0 * sizeof(float)},
	{"tyres.pressure_fr", TELEM_PKT_TYRES, fmt_float1, offsetof(telemetry_tyres_t, tyre_pressure) + 1 * sizeof(float)},
	{"tyres.pressure_rl", TELEM_PKT_TYRES, fmt_float1, offsetof(telemetry_tyres_t, tyre_pressure) + 2 * sizeof(float)},
	{"tyres.pressure_rr", TELEM_PKT_TYRES, fmt_float1, offsetof(telemetry_tyres_t, tyre_pressure) + 3 * sizeof(float)},
	{"tyres.compound", TELEM_PKT_TYRES, fmt_enum, offsetof(telemetry_tyres_t, tyre_compound)},

	/* session_id.* → TELEM_PKT_SESSION_ID */
	{"session_id.track_name", TELEM_PKT_SESSION_ID, fmt_string, offsetof(telemetry_session_id_t, track_name)},
	{"session_id.car_model", TELEM_PKT_SESSION_ID, fmt_string, offsetof(telemetry_session_id_t, car_model)},
	{"session_id.session_type", TELEM_PKT_SESSION_ID, fmt_enum, offsetof(telemetry_session_id_t, session_type)},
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