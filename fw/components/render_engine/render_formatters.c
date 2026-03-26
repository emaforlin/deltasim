#include "include/render_formatters.h"
#include "telemetry_protocol.h"
#include <stdbool.h>
#include <stdio.h>

bool fmt_rpm(const telemetry_dashboard_t *d, char *buf, size_t len) {
	snprintf(buf, len, "%d", d->rpm);
	return true;
}

bool fmt_speed(const telemetry_dashboard_t *d, char *buf, size_t len) {
	snprintf(buf, len, "%d", d->speed_kph);
	return true;
}

bool fmt_gear(const telemetry_dashboard_t *d, char *buf, size_t len) {
	if (d->gear == -1) {
		snprintf(buf, len, "R");
	} else if (d->gear == 0) {
		snprintf(buf, len, "N");
	} else {
		snprintf(buf, len, "%d", d->gear);
	}
	return true;
}

bool fmt_throttle(const telemetry_dashboard_t *d, char *buf, size_t len) {
	snprintf(buf, len, "%d", d->throttle_pct);
	return true;
}

bool fmt_brake(const telemetry_dashboard_t *d, char *buf, size_t len) {
	snprintf(buf, len, "%d", d->brake_pct);
	return true;
}

bool fmt_clutch(const telemetry_dashboard_t *d, char *buf, size_t len) {
	snprintf(buf, len, "%d", d->clutch_pct);
	return true;
}

bool fmt_fuel(const telemetry_dashboard_t *d, char *buf, size_t len) {
	snprintf(buf, len, "%d", d->fuel_pct);
	return true;
}
