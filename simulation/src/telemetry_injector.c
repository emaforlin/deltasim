/**
 * @file telemetry_injector.c
 * @brief Synthetic telemetry generator for the desktop simulation.
 *
 * Builds proper framed binary packets and feeds them byte-by-byte through
 * telemetry_consumer_feed_byte(), exercising the full pipeline: framing,
 * CRC, snapshot update, and render engine dispatch.
 *
 * When --serial is passed, falls back to reading from a real serial port
 * (e.g. a socat pty pair) instead.
 */

#include "telemetry_injector.h"
#include "telemetry_consumer.h"
#include "telemetry_protocol.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* ── Packet builder ───────────────────────────────────────────────────── */

static void inject_packet(uint8_t type, const void *payload, uint8_t len,
						  render_engine_t *render) {
	uint8_t frame[TELEMETRY_HEADER_SIZE + TELEMETRY_MAX_PAYLOAD +
				   TELEMETRY_CRC_SIZE];

	frame[0] = TELEMETRY_START_BYTE_1;
	frame[1] = TELEMETRY_START_BYTE_2;
	frame[2] = type;
	frame[3] = len;
	if (len > 0) {
		memcpy(&frame[4], payload, len);
	}

	/* CRC-8 over TYPE + LENGTH + PAYLOAD */
	uint8_t crc_len = (uint8_t)(2 + len);
	frame[4 + len] = telemetry_crc8(&frame[2], crc_len);

	size_t frame_size = TELEMETRY_HEADER_SIZE + len + TELEMETRY_CRC_SIZE;
	for (size_t i = 0; i < frame_size; i++) {
		telemetry_status_t s = telemetry_consumer_feed_byte(frame[i]);
		if (s == TELEM_PACKET_READY) {
			const telemetry_snapshot_t *snap =
				telemetry_consumer_get_snapshot();
			switch (type) {
			case TELEM_PKT_POWERTRAIN:
				render_engine_update(render, TELEM_PKT_POWERTRAIN,
									&snap->powertrain);
				break;
			case TELEM_PKT_SESSION:
				render_engine_update(render, TELEM_PKT_SESSION, &snap->session);
				break;
			case TELEM_PKT_ELECTRONICS:
				render_engine_update(render, TELEM_PKT_ELECTRONICS,
									&snap->electronics);
				break;
			default:
				break;
			}
		}
	}
}

/* ── Synthetic data generator ─────────────────────────────────────────── */

static const uint16_t gear_rpm_up[] = {0, 7800, 7600, 7400, 7200, 7000, 6800};
static const float gear_ratio[] = {0.0f, 3.6f, 2.2f, 1.5f, 1.1f, 0.88f, 0.73f};

static void synthetic_loop(render_engine_t *render) {
	float t = 0.0f;
	int8_t gear = 1;
	float rpm_f = 3000.0f;
	uint16_t lap = 1;
	uint32_t lap_time_ms = 0;
	uint32_t best_lap_ms = 92400;
	uint32_t last_lap_ms = 0;

	while (1) {
		float dt = 0.02f;
		t += dt;

		/* Throttle / brake follow a sawtooth-ish pattern */
		float throttle_raw = 0.5f + 0.5f * sinf(t * 1.3f);
		float brake_raw = fmaxf(0.0f, -sinf(t * 1.3f));
		uint8_t throttle_pct = (uint8_t)(throttle_raw * 100.0f);
		uint8_t brake_pct = (uint8_t)(brake_raw * 80.0f);

		/* RPM responds to throttle */
		float rpm_target =
			2000.0f + 6500.0f * throttle_raw * (gear <= 3 ? 1.0f : 0.85f);
		rpm_f += (rpm_target - rpm_f) * 3.0f * dt;

		/* Auto-shift */
		if (gear < 6 && rpm_f > gear_rpm_up[gear]) {
			gear++;
			rpm_f *= 0.65f;
		} else if (gear > 1 && rpm_f < 2500.0f) {
			gear--;
			rpm_f *= 1.4f;
		}

		if (rpm_f < 800.0f)
			rpm_f = 800.0f;
		if (rpm_f > 8500.0f)
			rpm_f = 8500.0f;

		float speed = rpm_f * gear_ratio[gear] * 0.006f;

		/* Lap timing */
		lap_time_ms += (uint32_t)(dt * 1000.0f);
		if (lap_time_ms > 90000 + (uint32_t)(5000.0f * sinf(t * 0.03f))) {
			last_lap_ms = lap_time_ms;
			if (lap_time_ms < best_lap_ms) {
				best_lap_ms = lap_time_ms;
			}
			lap_time_ms = 0;
			lap++;
			if (lap > 30)
				lap = 1;
		}

		telemetry_powertrain_t pt = {
			.rpm = (uint16_t)rpm_f,
			.gear = gear,
			.speed_kph = speed,
			.fuel_kg = 40.0f - fmodf(t * 0.3f, 40.0f),
			.water_temp_c = 88.0f + 7.0f * sinf(t * 0.05f),
			.throttle_pct = throttle_pct,
			.brake_pct = brake_pct,
			.clutch_pct = 0,
		};
		inject_packet(TELEM_PKT_POWERTRAIN, &pt, sizeof(pt), render);

		telemetry_electronics_t el = {
			.abs_level = 3,
			.tc_level = 2,
			.engine_map = 1,
			.flags = (brake_pct > 40 ? TELEM_FLAG_ABS_ACTIVE : 0) |
					 (throttle_pct > 90 ? TELEM_FLAG_TC_ACTIVE : 0) |
					 TELEM_FLAG_IGNITION,
		};
		inject_packet(TELEM_PKT_ELECTRONICS, &el, sizeof(el), render);

		telemetry_session_t sess = {
			.current_lap_time_ms = lap_time_ms,
			.best_lap_time_ms = best_lap_ms,
			.last_lap_time_ms = last_lap_ms,
			.current_lap = lap,
			.total_laps = 30,
			.position = 3,
			.total_cars = 20,
			.track_status = 0,
		};
		inject_packet(TELEM_PKT_SESSION, &sess, sizeof(sess), render);

		usleep(20 * 1000); /* ~50 Hz */
	}
}

/* ── Serial reader (socat path) ───────────────────────────────────────── */

static void serial_loop(const char *port, render_engine_t *render) {
	FILE *fp = fopen(port, "rb");
	if (!fp) {
		fprintf(stderr, "[E][injector] Cannot open serial port: %s\n", port);
		return;
	}

	int c;
	while ((c = fgetc(fp)) != EOF) {
		telemetry_status_t s = telemetry_consumer_feed_byte((uint8_t)c);
		if (s == TELEM_PACKET_READY) {
			const telemetry_snapshot_t *snap =
				telemetry_consumer_get_snapshot();
			if (snap->powertrain_valid) {
				render_engine_update(render, TELEM_PKT_POWERTRAIN,
									&snap->powertrain);
			}
			if (snap->session_valid) {
				render_engine_update(render, TELEM_PKT_SESSION, &snap->session);
			}
			if (snap->electronics_valid) {
				render_engine_update(render, TELEM_PKT_ELECTRONICS,
									&snap->electronics);
			}
		}
	}
	fclose(fp);
}

/* ── Thread entry point ───────────────────────────────────────────────── */

void *telemetry_thread(void *arg) {
	injector_args_t *a = (injector_args_t *)arg;
	telemetry_consumer_init();

	if (a->serial_port) {
		serial_loop(a->serial_port, a->render);
	} else {
		synthetic_loop(a->render);
	}

	return NULL;
}
