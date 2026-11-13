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

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ── Framing constants ────────────────────────────────────────────────── */

#define TELEMETRY_START_BYTE_1 0xAA
#define TELEMETRY_START_BYTE_2 0x55
#define TELEMETRY_MAX_PAYLOAD 64 /* largest struct (session id, 49B) + growth margin */
#define TELEMETRY_HEADER_SIZE 4	 /* START(2) + TYPE(1) + LENGTH(1)  */
#define TELEMETRY_CRC_SIZE 1
/* A whole framed packet, largest case: HEADER(4) + MAX_PAYLOAD(64) + CRC(1) = 69 */
#define TELEMETRY_MAX_FRAME_SIZE (TELEMETRY_HEADER_SIZE + TELEMETRY_MAX_PAYLOAD + TELEMETRY_CRC_SIZE)

/* ── Packet types ─────────────────────────────────────────────────────── */

typedef enum {
	TELEM_PKT_POWERTRAIN = 0x01,  /**< Powertrain & transmission       */
	TELEM_PKT_SESSION = 0x02,	  /**< Lap / sector timing, flags      */
	TELEM_PKT_ELECTRONICS = 0x03, /**< TC, ABS, setup, limits          */
	TELEM_PKT_TYRES = 0x04,		  /**< Tyre pressures, temps, compounds */
	TELEM_PKT_SESSION_ID = 0x05,  /**< Track name, car model */
	TELEM_PKT_SYSTEM = 0x10,	  /**< System control packet */
	TELEM_PKT_HEARTBEAT = 0xFE,	  /**< Keep-alive, zero-length payload */
} telemetry_packet_type_t;

/* ── "No value" ──────────────────────────────────────────────────────────
 * A field the game does not have, or has not set yet, carries a value its
 * quantity can never take, and the dash shows a placeholder instead of a
 * number. 0 is "no value" only where 0 cannot be a reading: no lap takes 0 ms
 * and no race is 0 laps long, but a lap counter can be 0. A field not listed
 * here has no sentinel, and every value it carries is a reading. */
#define TELEM_TIME_NONE 0u			/* every *_time_ms (uint32)            -> "-:--.---" */
#define TELEM_TIME_MAX_MS 86400000u /* 24 h: a longer time is TELEM_TIME_NONE            */
#define TELEM_COUNT_NONE 0u			/* total_laps (uint16)                 -> "--"       */
#define TELEM_ENUM_NONE 0xFFu		/* session_type, tyre_compound (uint8) -> "--"       */
#define TELEM_FLOAT_NONE NAN		/* any float reading                   -> "--"       */

/* Electronics flags */
#define TELEM_FLAG_IGNITION (1u << 0)
#define TELEM_FLAG_STARTER (1u << 1)
#define TELEM_FLAG_PIT_LIMITER (1u << 2)
#define TELEM_FLAG_ABS_ACTIVE (1u << 3)
#define TELEM_FLAG_TC_ACTIVE (1u << 4)
#define TELEM_FLAG_HEADLIGHTS (1u << 5)
#define TELEM_FLAG_FLASH_HEADLIGHTS (1u << 6)

/* ── Payload: Electronics (TELEM_PKT_ELECTRONICS) ──────────────────────── */
typedef struct __attribute__((packed)) {
	uint8_t abs_level;
	uint8_t tc_level;
	uint8_t engine_map;
	uint8_t flags; /**< Includes pit limiter, abs/tc active, etc */
	float brake_temp[4];
	/* New fields go here, at the end: see the layout asserts below. */
	uint8_t tc_cut;
} telemetry_electronics_t;

/* ── Payload: Powertrain (TELEM_PKT_POWERTRAIN) ──────────────────────── */
typedef struct __attribute__((packed)) {
	int8_t gear; /** < Protocol gear: -1 = R, 0 = N, 1..G-1 = Forward - G = number of gears */
	uint8_t throttle_pct;
	uint8_t brake_pct;
	uint8_t clutch_pct;
	uint16_t rpm;
	float speed;
	float fuel_remaining;
	float fuel_per_lap;
	float laps_remaining_on_fuel;
	float water_temp;
	float oil_temp;
	/* New fields go here, at the end: see the layout asserts below. */
	float fuel_used; /**< Liters used since the last refuel or session change; TELEM_FLOAT_NONE if unknown */
} telemetry_powertrain_t;

/* ── Payload: Session (TELEM_PKT_SESSION) ──────────────────────────────── */
typedef struct __attribute__((packed)) {
	int16_t delta_time_ms;

	uint32_t current_lap_time_ms;
	uint32_t best_lap_time_ms;
	uint32_t last_lap_time_ms;

	uint32_t current_sector_time_ms;
	uint32_t last_sector_time_ms;

	uint16_t current_lap;
	uint16_t total_laps;
	int16_t position;
	int16_t total_cars;

	/* New fields go here, at the end: see the layout asserts below. */
	uint32_t predicted_lap_time_ms;
} telemetry_session_t;

typedef struct __attribute__((packed)) {
	float tyre_pressure[4];
	float tyre_temp[4];
	uint8_t tyre_compound;
} telemetry_tyres_t;

typedef struct __attribute__((packed)) {
	char track_name[24];
	char car_model[24];
	uint8_t session_type;
} telemetry_session_id_t;

/* ── Payload: System command (TELEM_PKT_SYSTEM) ───────────────────────── */
/*  ┌─────────┬─────┬──────────────┐
 *  │ COMMAND │ SEQ │ ARGS(0..40)  │      arg count = LEN - 2
 *  └─────────┴─────┴──────────────┘                                      *
 *
 * There is no separate arg-length byte: two sources for the same number is
 * a disagreement waiting to happen, and the framing layer already validates
 * LENGTH against TELEMETRY_MAX_PAYLOAD.
 *
 * SEQ exists because there is no ACK path — the host repeats a command frame
 * 2-3 times and the consumer drops repeats of an already-accepted
 * (COMMAND, SEQ) pair. Absolute commands (SET_SCREEN 2) would survive
 * re-application anyway; relative ones (CYCLE_SCREEN +1) would not.        */

#define TELEM_CMD_HEADER_SIZE 2 /* COMMAND + SEQ */
#define TELEM_CMD_MAX_ARGS 40	/* SET_SKIN needs 32; 2+40 fits MAX_PAYLOAD */

typedef enum {
	SYS_CMD_NOP = 0x00,
	SYS_CMD_SET_SCREEN = 0x01,	 /* u8  index, 0-based        */
	SYS_CMD_CYCLE_SCREEN = 0x02, /* i8  delta, wraps          */
	SYS_CMD_SET_SKIN = 0x03,	 /* char[1..32], NUL-padded   */
	SYS_CMD_RELOAD_SKIN = 0x04,
	SYS_CMD_SET_BACKLIGHT = 0x05, /* u8  0..100 percent        */
	SYS_CMD_DEBUG_OVERLAY = 0x06, /* u8  0=hide 1=show 2=toggle*/
	SYS_CMD_REBOOT = 0x7F,
} system_cmd_ops_t;

/* Wire layout, as it appears in the packet payload. */
typedef struct __attribute__((packed)) {
	uint8_t command;
	uint8_t seq;
	uint8_t args[TELEM_CMD_MAX_ARGS];
} telemetry_system_command_t;

/* Queue element: decoded, never transmitted, so `arg_len` is carried
 * explicitly (the wire derives it from LEN) and no packing is needed. */
typedef struct {
	uint8_t command;
	uint8_t seq;
	uint8_t arg_len; /* 0..TELEM_CMD_MAX_ARGS */
	uint8_t args[TELEM_CMD_MAX_ARGS];
} telemetry_command_t;

#ifdef __cplusplus
#define TELEMETRY_STATIC_ASSERT(cond, msg) static_assert(cond, msg)
#else
#define TELEMETRY_STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)
#endif

TELEMETRY_STATIC_ASSERT(sizeof(telemetry_powertrain_t) <= TELEMETRY_MAX_PAYLOAD, "powertrain payload too large");
TELEMETRY_STATIC_ASSERT(sizeof(telemetry_session_t) <= TELEMETRY_MAX_PAYLOAD, "session payload too large");
TELEMETRY_STATIC_ASSERT(sizeof(telemetry_electronics_t) <= TELEMETRY_MAX_PAYLOAD, "electronics payload too large");
TELEMETRY_STATIC_ASSERT(sizeof(telemetry_tyres_t) <= TELEMETRY_MAX_PAYLOAD, "tyres payload too large");
TELEMETRY_STATIC_ASSERT(sizeof(telemetry_session_id_t) <= TELEMETRY_MAX_PAYLOAD, "session id payload too large");
TELEMETRY_STATIC_ASSERT(sizeof(telemetry_system_command_t) <= TELEMETRY_MAX_PAYLOAD,
						"system command payload too large");

/* The shortest payload each packet accepts: its layout before a field was appended
 * (#107 for session and electronics, #110 for powertrain). The consumer reads the
 * fields a shorter payload lacks as "unavailable", so an older exporter or .trec
 * recording still drives every field it carries: 0 for predicted_lap_time_ms
 * (TELEM_TIME_NONE) and tc_cut ("off or unavailable"), and TELEM_FLOAT_NONE for
 * fuel_used, where 0 is a reading (nothing used yet). Firmware older than the field
 * reads a longer payload's first fields and ignores the rest. */
#define TELEM_SESSION_MIN_PAYLOAD 30	 /* up to total_cars */
#define TELEM_ELECTRONICS_MIN_PAYLOAD 20 /* up to brake_temp */
#define TELEM_POWERTRAIN_MIN_PAYLOAD 30	 /* up to oil_temp */
#define TELEM_TYRES_MIN_PAYLOAD 32
#define TELEM_SESSION_ID_MIN_PAYLOAD 48

/* Pin the layouts that firmware already in the field reads. The consumer copies a
 * payload by offset, so a field inserted mid-struct moves every field after it, and
 * a dash built from the old header then shows one value under another's name.
 * Append new fields at the end, and update the sizes here. */
TELEMETRY_STATIC_ASSERT(offsetof(telemetry_session_t, predicted_lap_time_ms) == TELEM_SESSION_MIN_PAYLOAD,
						"session fields before predicted_lap_time_ms moved");
TELEMETRY_STATIC_ASSERT(sizeof(telemetry_session_t) == 34, "session layout changed: append, then update this");
TELEMETRY_STATIC_ASSERT(offsetof(telemetry_electronics_t, tc_cut) == TELEM_ELECTRONICS_MIN_PAYLOAD,
						"electronics fields before tc_cut moved");
TELEMETRY_STATIC_ASSERT(sizeof(telemetry_electronics_t) == 21, "electronics layout changed: append, then update this");
TELEMETRY_STATIC_ASSERT(offsetof(telemetry_powertrain_t, fuel_used) == TELEM_POWERTRAIN_MIN_PAYLOAD,
						"powertrain fields before fuel_used moved");
TELEMETRY_STATIC_ASSERT(sizeof(telemetry_powertrain_t) == 34, "powertrain layout changed: append, then update this");
/* Keeps TELEM_CMD_HEADER_SIZE honest: arg_len is derived as LENGTH minus it,
 * so a field added to the wire struct must be reflected here too. */
TELEMETRY_STATIC_ASSERT(sizeof(telemetry_system_command_t) == TELEM_CMD_HEADER_SIZE + TELEM_CMD_MAX_ARGS,
						"system command header size out of sync with wire struct");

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