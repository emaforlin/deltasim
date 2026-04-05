/**
 * @file serial_telemetry_protocol.h
 * @brief Binary packet protocol for serial telemetry communication.
 *
 * Packet format:
 * ┌──────────┬──────┬────────┬─────────────┬──────┐
 * │ START(2) │ TYPE │ LENGTH │ PAYLOAD(N)  │ CRC8 │
 * │ 0xAA 55  │ 1B   │ 1B     │ 0..240B     │ 1B   │
 * └──────────┴──────┴────────┴─────────────┴──────┘
 *
 * - START:   Two sync bytes (0xAA, 0x55) for frame detection.
 * - TYPE:    Identifies the payload schema (see telemetry_packet_type_t).
 * - LENGTH:  Number of bytes in PAYLOAD (0..TELEMETRY_MAX_PAYLOAD).
 * - PAYLOAD: Type-specific binary data, little-endian.
 * - CRC8:    CRC-8/MAXIM over TYPE + LENGTH + PAYLOAD.
 */

#ifndef TELEMETRY_PROTOCOL_H
#define TELEMETRY_PROTOCOL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ── Framing constants ────────────────────────────────────────────────── */

#define TELEMETRY_START_BYTE_1 0xAA
#define TELEMETRY_START_BYTE_2 0x55
#define TELEMETRY_MAX_PAYLOAD 240
#define TELEMETRY_HEADER_SIZE 4 /* START(2) + TYPE(1) + LENGTH(1)  */
#define TELEMETRY_CRC_SIZE 1

/* ── Packet types ─────────────────────────────────────────────────────── */

typedef enum {
	TELEM_PKT_POWERTRAIN = 0x01,  /**< Powertrain & transmission       */
	TELEM_PKT_SESSION = 0x02,	  /**< Lap / sector timing, flags      */
	TELEM_PKT_ELECTRONICS = 0x03, /**< TC, ABS, setup, limits          */
	TELEM_PKT_HEARTBEAT = 0xFE,	  /**< Keep-alive, zero-length payload */
} telemetry_packet_type_t;

/* Electronics flags */
#define TELEM_FLAG_PIT_LIMITER (1u << 0)
#define TELEM_FLAG_ABS_ACTIVE (1u << 1)
#define TELEM_FLAG_TC_ACTIVE (1u << 2)
#define TELEM_FLAG_DRS_ENABLED (1u << 3)
#define TELEM_FLAG_DRS_ACTIVE (1u << 4)
#define TELEM_FLAG_HEADLIGHTS (1u << 5)
#define TELEM_FLAG_IGNITION (1u << 6)
#define TELEM_FLAG_STARTER (1u << 7)

/* ── Payload: Powertrain (TELEM_PKT_POWERTRAIN) ──────────────────────── */
typedef struct __attribute__((packed)) {
	uint16_t rpm;
	int8_t gear; /**< Protocol gear: -1 = R, 0 = N, 1..N = Forward */
	float speed_kph;
	float fuel_kg;
	float water_temp_c;
	uint8_t throttle_pct;
	uint8_t brake_pct;
	uint8_t clutch_pct;
} telemetry_powertrain_t;

/* ── Payload: Session (TELEM_PKT_SESSION) ──────────────────────────────── */
typedef struct __attribute__((packed)) {
	uint32_t current_lap_time_ms;
	uint32_t best_lap_time_ms;
	uint32_t last_lap_time_ms;
	uint16_t current_lap;
	uint16_t total_laps;
	int16_t position;
	int16_t total_cars;
	uint8_t track_status; /**< e.g. Green, Fast, Flooded */
} telemetry_session_t;

/* ── Payload: Electronics (TELEM_PKT_ELECTRONICS) ──────────────────────── */
typedef struct __attribute__((packed)) {
	uint8_t abs_level;
	uint8_t tc_level;
	uint8_t engine_map;
	uint8_t flags; /**< Includes pit limiter, abs/tc active, etc */
} telemetry_electronics_t;

/* ── Raw packet structure (used internally by parser) ─────────────────── */
typedef struct {
	uint8_t type;
	uint8_t length;
	uint8_t payload[TELEMETRY_MAX_PAYLOAD];
	uint8_t crc;
} telemetry_raw_packet_t;

/* ── CRC-8/MAXIM ─────────────────────────────────────────────────────── */

/**
 * @brief Compute CRC-8/MAXIM (poly 0x31, init 0x00, no reflect/xor).
 * @param data  Pointer to byte buffer.
 * @param len   Number of bytes.
 * @return      CRC-8 value.
 */
static inline uint8_t telemetry_crc8(const uint8_t *data, uint8_t len) {
	uint8_t crc = 0x00;
	for (uint8_t i = 0; i < len; i++) {
		crc ^= data[i];
		for (uint8_t bit = 0; bit < 8; bit++) {
			if (crc & 0x80) {
				crc = (crc << 1) ^ 0x31;
			} else {
				crc <<= 1;
			}
		}
	}
	return crc;
}

#ifdef __cplusplus
}
#endif

#endif /* TELEMETRY_PROTOCOL_H */