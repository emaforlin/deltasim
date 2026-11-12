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

/* render_engine_update() is NOT called here — LVGL is not thread-safe.
 * The main thread polls telemetry_consumer and drives render_engine_update(). */

/* ── Packet builder ───────────────────────────────────────────────────── */

static void inject_packet(uint8_t type, const void *payload, uint8_t len) {
	uint8_t frame[TELEMETRY_MAX_FRAME_SIZE];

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
		telemetry_consumer_feed_byte(frame[i]);
	}
}

/* ── Synthetic data generator ─────────────────────────────────────────── */

#define SIM_DT 0.02f
#define SIM_USLEEP 16000
#define NUM_GEARS 7
#define IDLE_RPM 1200.0f
#define REDLINE_RPM 8500.0f
#define SHIFT_UP_RPM 8200.0f
#define SHIFT_DN_RPM 3000.0f

static const float final_drive = 3.44f;
static const float tire_circumference_m = 2.07f;
static const float gear_ratios[NUM_GEARS] = {0.0f, 3.91f, 2.56f, 1.81f, 1.39f, 1.13f, 0.95f};

static float speed_to_rpm(float speed_ms, int8_t gear) {
	if (gear < 1 || gear > 6)
		return IDLE_RPM;
	float wheel_rps = speed_ms / tire_circumference_m;
	float rpm = wheel_rps * 60.0f * gear_ratios[gear] * final_drive;
	return fmaxf(IDLE_RPM, fminf(rpm, REDLINE_RPM));
}

/* Lap is modelled as a series of segments: accelerate, brake, corner, repeat.
 * Each segment defines a target speed and whether driver is on throttle or brake. */
typedef struct {
	float duration_s;
	float target_speed_kph;
	float throttle;
	float brake;
} track_segment_t;

/* ~92s lap loosely inspired by a GT3 circuit */
static const track_segment_t track[] = {
	/* Straight 1 (pit straight) */
	{6.0f, 270.0f, 1.00f, 0.00f},
	/* Brake into T1 */
	{2.0f, 80.0f, 0.00f, 0.90f},
	/* T1 mid-corner */
	{2.5f, 90.0f, 0.40f, 0.00f},
	/* Short accel */
	{3.0f, 180.0f, 1.00f, 0.00f},
	/* Brake T2 */
	{1.5f, 70.0f, 0.00f, 0.85f},
	/* T2-T3 chicane */
	{3.0f, 85.0f, 0.50f, 0.00f},
	/* Accel out of chicane */
	{5.0f, 230.0f, 1.00f, 0.00f},
	/* Brake T4 (heavy) */
	{2.5f, 60.0f, 0.00f, 0.95f},
	/* T4 hairpin */
	{3.0f, 65.0f, 0.35f, 0.00f},
	/* Long back straight */
	{8.0f, 280.0f, 1.00f, 0.00f},
	/* Brake T5 */
	{2.0f, 110.0f, 0.00f, 0.80f},
	/* T5 fast kink */
	{1.5f, 120.0f, 0.70f, 0.00f},
	/* Accel */
	{4.0f, 240.0f, 1.00f, 0.00f},
	/* Brake T6 */
	{1.8f, 90.0f, 0.00f, 0.88f},
	/* T6 */
	{2.5f, 95.0f, 0.45f, 0.00f},
	/* Short straight */
	{3.0f, 200.0f, 1.00f, 0.00f},
	/* Brake T7 */
	{1.5f, 75.0f, 0.00f, 0.85f},
	/* T7 */
	{2.0f, 80.0f, 0.40f, 0.00f},
	/* Accel to T8 */
	{3.5f, 210.0f, 1.00f, 0.00f},
	/* Brake T8 */
	{1.5f, 100.0f, 0.00f, 0.78f},
	/* T8 */
	{2.0f, 105.0f, 0.55f, 0.00f},
	/* Final straight */
	{7.0f, 260.0f, 1.00f, 0.00f},
	/* Brake into T1 (lap boundary) */
	{2.2f, 85.0f, 0.00f, 0.90f},
};
#define NUM_SEGMENTS (sizeof(track) / sizeof(track[0]))

static float clampf(float v, float lo, float hi) { return fmaxf(lo, fminf(hi, v)); }

static void synthetic_loop(void) {
	float speed_ms = 0.0f;
	int8_t gear = 1;
	uint16_t lap = 1;
	uint32_t lap_time_ms = 0;
	uint32_t best_lap_ms = 0;
	uint32_t last_lap_ms = 0;
	const float fuel_tank_kg = 110.0f;
	float fuel_kg = fuel_tank_kg;
	float water_temp = 78.0f;
	float oil_temp = 82.0f;
	/* Per-corner tyre temps (°C): FL, FR, RL, RR */
	float tyre_temp[4] = {80.0f, 80.0f, 80.0f, 80.0f};
	/* Per-corner brake disc temps (°C): FL, FR, RL, RR */
	float brake_temp[4] = {250.0f, 250.0f, 250.0f, 250.0f};
	int seg_idx = 0;
	float seg_time = 0.0f;
	uint32_t tick = 0;
	float throttle = 0.0f;
	float brake = 0.0f;

	while (1) {
		const track_segment_t *seg = &track[seg_idx];
		float target_speed_ms = seg->target_speed_kph / 3.6f;

		/* Pedal inputs ramp toward segment targets — models foot travel time.
		 * Brake application is faster than throttle (real driver behavior). */
		throttle += (seg->throttle - throttle) * clampf(12.0f * SIM_DT, 0.0f, 1.0f);
		brake += (seg->brake - brake) * clampf(18.0f * SIM_DT, 0.0f, 1.0f);

		/* Approach target speed with physically-plausible acceleration/deceleration */
		float speed_error = target_speed_ms - speed_ms;
		if (throttle > 0.1f) {
			float power_factor = 1.0f / (1.0f + speed_ms * 0.01f);
			speed_ms += throttle * power_factor * 25.0f * SIM_DT;
			if (speed_ms > target_speed_ms)
				speed_ms = target_speed_ms;
		} else if (brake > 0.1f) {
			speed_ms += speed_error * 2.5f * SIM_DT;
			if (speed_ms < target_speed_ms)
				speed_ms = target_speed_ms;
		} else {
			speed_ms += speed_error * 1.0f * SIM_DT;
		}
		speed_ms = clampf(speed_ms, 0.0f, 300.0f / 3.6f);

		/* Auto-shift based on RPM thresholds */
		float rpm = speed_to_rpm(speed_ms, gear);
		if (gear < 6 && rpm >= SHIFT_UP_RPM) {
			gear++;
			rpm = speed_to_rpm(speed_ms, gear);
		} else if (gear > 1 && rpm <= SHIFT_DN_RPM && brake < 0.1f) {
			gear--;
			rpm = speed_to_rpm(speed_ms, gear);
		}
		if (speed_ms < 5.0f)
			gear = 1;

		/* Fuel burn: ~2.8 kg/lap at full throttle, proportional */
		fuel_kg -= throttle * 0.0006f * SIM_DT * 50.0f;
		if (fuel_kg < 0.0f)
			fuel_kg = fuel_tank_kg; /* refuelled to full: the stint starts again */

		/* Water temp: rises under throttle, cools under braking/coasting */
		float temp_target = 82.0f + throttle * 16.0f - brake * 4.0f;
		water_temp += (temp_target - water_temp) * 0.3f * SIM_DT;
		water_temp = clampf(water_temp, 70.0f, 105.0f);

		/* Oil temp: lags water temp, runs a little hotter */
		float oil_target = water_temp + 8.0f + throttle * 6.0f;
		oil_temp += (oil_target - oil_temp) * 0.15f * SIM_DT;
		oil_temp = clampf(oil_temp, 75.0f, 130.0f);

		/* Tyre temps: fronts heat under braking, rears under traction; all
		 * shed heat toward ambient when coasting. Corner load bias makes the
		 * outer/loaded tyres run slightly hotter. */
		float front_heat = brake * 22.0f + (speed_ms * 0.05f);
		float rear_heat = throttle * 18.0f + (speed_ms * 0.05f);
		float tyre_target[4] = {
			85.0f + front_heat,			/* FL */
			85.0f + front_heat * 0.92f, /* FR */
			85.0f + rear_heat * 0.95f,	/* RL */
			85.0f + rear_heat,			/* RR */
		};
		for (int i = 0; i < 4; i++) {
			tyre_temp[i] += (tyre_target[i] - tyre_temp[i]) * 0.4f * SIM_DT;
			tyre_temp[i] = clampf(tyre_temp[i], 60.0f, 130.0f);
		}

		/* Brake discs: heat with brake pressure times speed (the energy being
		 * shed), the fronts taking most of it, and cool toward 200 °C faster
		 * the more air flows over them. */
		float brake_power = brake * speed_ms;
		float brake_cooling = 0.02f + speed_ms * 0.0015f;
		for (int i = 0; i < 4; i++) {
			float share = i < 2 ? 4.0f : 2.4f;
			brake_temp[i] += (brake_power * share - (brake_temp[i] - 200.0f) * brake_cooling) * SIM_DT;
			brake_temp[i] = clampf(brake_temp[i], 100.0f, 1000.0f);
		}

		/* ABS triggers during heavy braking, TC during wheelspin on corner exit */
		uint8_t brake_pct = (uint8_t)(brake * 100.0f);
		uint8_t throttle_pct = (uint8_t)(throttle * 100.0f);
		uint8_t flags = TELEM_FLAG_IGNITION;
		if (brake > 0.7f && speed_ms > 15.0f)
			flags |= TELEM_FLAG_ABS_ACTIVE;
		if (throttle > 0.8f && speed_ms < 30.0f && gear <= 3)
			flags |= TELEM_FLAG_TC_ACTIVE;
		/* Headlight flash: a short burst every 8 s, like a driver signalling to pass. */
		if (tick % 400 < 20)
			flags |= TELEM_FLAG_FLASH_HEADLIGHTS;

		float speed_kph = speed_ms * 3.6f;

		/* Powertrain — every tick (50 Hz) */
		float fuel_per_lap = 2.8f;
		telemetry_powertrain_t pt = {
			.rpm = (uint16_t)rpm,
			.gear = gear,
			.speed = speed_kph,
			.fuel_remaining = fuel_kg,
			.fuel_per_lap = fuel_per_lap,
			.fuel_used = fuel_tank_kg - fuel_kg,
			.laps_remaining_on_fuel = fuel_kg / fuel_per_lap,
			.water_temp = water_temp,
			.oil_temp = oil_temp,
			.throttle_pct = throttle_pct,
			.brake_pct = brake_pct,
			.clutch_pct = 0,
		};
		inject_packet(TELEM_PKT_POWERTRAIN, &pt, sizeof(pt));

		telemetry_electronics_t el = {
			.abs_level = 5,
			.tc_level = 3,
			.engine_map = 1,
			.flags = flags,
			.tc_cut = (uint8_t)(1 + (tick / 500) % 4), /* steps 1..4, every 10 s */
		};
		for (int i = 0; i < 4; i++) {
			el.brake_temp[i] = brake_temp[i];
		}
		inject_packet(TELEM_PKT_ELECTRONICS, &el, sizeof(el));

		int16_t delta_ms = (int16_t)(sinf((float)tick * 0.01f) * 600.0f);
		/* Predicted lap: the best lap plus the live delta, as the iRacing provider
		 * derives it, so it moves with the delta; 0 (unavailable) before a best lap. */
		uint32_t predicted_ms = best_lap_ms > 0 ? (uint32_t)((int32_t)best_lap_ms + delta_ms) : 0;
		telemetry_session_t sess = {
			.delta_time_ms = delta_ms,
			.current_lap_time_ms = lap_time_ms,
			.best_lap_time_ms = best_lap_ms,
			.last_lap_time_ms = last_lap_ms,
			.current_sector_time_ms = lap_time_ms % 31000,
			.last_sector_time_ms = 30500,
			.current_lap = lap,
			.total_laps = 30,
			.position = (int16_t)(3 + (lap % 3)),
			.total_cars = 24,
			.predicted_lap_time_ms = predicted_ms,
		};
		inject_packet(TELEM_PKT_SESSION, &sess, sizeof(sess));

		/* Electronics — every 5th tick (10 Hz) */
		if (tick % 5 == 2) {
		}
		/* Session — every 5th tick (10 Hz), offset from electronics */
		/* Delta oscillates around the reference lap (±0.6s) */

		if (tick % 5 == 0) {
		}

		/* Tyres — every 5th tick (10 Hz), offset from session.
		 * Pressures rise with temperature from a cold-set baseline. */
		telemetry_tyres_t ty = {
			.tyre_compound = 0, /* 0 = dry slick */
		};
		for (int i = 0; i < 4; i++) {
			ty.tyre_temp[i] = tyre_temp[i];
			/* ~27.5 psi cold, +0.05 psi per °C above baseline */
			ty.tyre_pressure[i] = 27.5f + (tyre_temp[i] - 80.0f) * 0.05f;
		}
		inject_packet(TELEM_PKT_TYRES, &ty, sizeof(ty));
		if (tick % 5 == 4) {
		}

		/* Session ID — static metadata, resent every ~2s (100 ticks) so a
		 * late-connecting consumer still picks it up. */
		if (tick % 100 == 0) {
			telemetry_session_id_t sid = {
				.session_type = 2, /* e.g. race */
			};
			snprintf(sid.track_name, sizeof(sid.track_name), "Spa-Francorchamps");
			snprintf(sid.car_model, sizeof(sid.car_model), "Ferrari 296 GT3");
			inject_packet(TELEM_PKT_SESSION_ID, &sid, sizeof(sid));
		}

		/* Advance segment */
		seg_time += SIM_DT;
		if (seg_time >= seg->duration_s) {
			seg_time -= seg->duration_s;
			seg_idx++;
			if (seg_idx >= (int)NUM_SEGMENTS) {
				seg_idx = 0;

				last_lap_ms = lap_time_ms;
				if (best_lap_ms == 0 || lap_time_ms < best_lap_ms)
					best_lap_ms = lap_time_ms;
				lap_time_ms = 0;
				lap++;
				if (lap > 30)
					lap = 1;
			}
		}

		lap_time_ms += (uint32_t)(SIM_DT * 1000.0f);
		tick++;
		usleep(SIM_USLEEP);
	}
}

/* ── Debug loop (mock) ────────────────────────────────────────────────── */

/**
 * @brief Minimal replacement for synthetic_loop() that emits only a few
 *        specific fields, for isolating render bindings during debugging.
 *
 * Sends a powertrain packet each tick with rpm/gear/speed sweeping through
 * plausible ranges; every other field is left at zero. Extend the struct
 * initializer below to exercise additional fields.
 */
static void __attribute__((unused)) debug_loop(void) {

	while (1) {

		telemetry_session_t pkt = {.current_lap_time_ms = 61002};

		inject_packet(TELEM_PKT_SESSION, &pkt, sizeof(pkt));

		usleep(SIM_USLEEP);
	}
}

/* ── Serial reader (socat path) ───────────────────────────────────────── */

static void serial_loop(const char *port) {
	FILE *fp = fopen(port, "rb");
	if (!fp) {
		fprintf(stderr, "[E][injector] Cannot open serial port: %s\n", port);
		return;
	}

	int c;
	while ((c = fgetc(fp)) != EOF) {
		telemetry_consumer_feed_byte((uint8_t)c);
	}
	fclose(fp);
}

/* ── Thread entry point ───────────────────────────────────────────────── */

void *telemetry_thread(void *arg) {
	injector_args_t *a = (injector_args_t *)arg;
	telemetry_consumer_init();

	if (a->serial_port) {
		serial_loop(a->serial_port);
	} else {
		/* debug_loop() emits only rpm/gear/speed; swap for synthetic_loop()
		 * to restore the full synthetic telemetry stream. */
		synthetic_loop();
	}

	return NULL;
}
