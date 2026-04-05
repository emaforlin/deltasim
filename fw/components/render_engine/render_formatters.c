#include "include/render_formatters.h"
#include "telemetry_protocol.h"
#include <stdbool.h>
#include <stdio.h>

bool fmt_rpm(const void *d, char *buf, size_t len) {
	const telemetry_powertrain_t *p = (const telemetry_powertrain_t *)d;
	snprintf(buf, len, "%d", p->rpm);
	return true;
}

bool fmt_speed(const void *d, char *buf, size_t len) {
	const telemetry_powertrain_t *p = (const telemetry_powertrain_t *)d;
	snprintf(buf, len, "%d", (int)p->speed_kph);
	return true;
}

bool fmt_gear(const void *d, char *buf, size_t len) {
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

bool fmt_throttle(const void *d, char *buf, size_t len) {
	const telemetry_powertrain_t *p = (const telemetry_powertrain_t *)d;
	snprintf(buf, len, "%d", p->throttle_pct);
	return true;
}

bool fmt_brake(const void *d, char *buf, size_t len) {
	const telemetry_powertrain_t *p = (const telemetry_powertrain_t *)d;
	snprintf(buf, len, "%d", p->brake_pct);
	return true;
}

bool fmt_clutch(const void *d, char *buf, size_t len) {
	const telemetry_powertrain_t *p = (const telemetry_powertrain_t *)d;
	snprintf(buf, len, "%d", p->clutch_pct);
	return true;
}

bool fmt_fuel(const void *d, char *buf, size_t len) {
	const telemetry_powertrain_t *p = (const telemetry_powertrain_t *)d;
	snprintf(buf, len, "%.1f", p->fuel_kg);
	return true;
}

