/**
 * @file telemetry_protocol.h
 * @brief Binary packet protocol between the exporter (host) and the dash.
 *
 * Packet format, the same in both directions:
 * ┌──────────┬──────┬────────┬─────────────┬──────┐
 * │ START(2) │ TYPE │ LENGTH │ PAYLOAD(N)  │ CRC8 │
 * │ 0xAA 55  │ 1B   │ 1B     │ 0..64B      │ 1B   │
 * └──────────┴──────┴────────┴─────────────┴──────┘
 *
 * - START:   Two sync bytes (0xAA, 0x55) for frame detection.
 * - TYPE:    Identifies the payload schema (see telemetry_packet_type_t).
 * - LENGTH:  Number of bytes in PAYLOAD (0..TELEMETRY_MAX_PAYLOAD).
 * - PAYLOAD: Type-specific binary data, little-endian.
 * - CRC8:    CRC-8/MAXIM over TYPE + LENGTH + PAYLOAD.
 *
 * telemetry_frame_build() packs a frame, for either direction.
 *
 * Packets, host -> dash: POWERTRAIN 0x01, SESSION 0x02, ELECTRONICS 0x03,
 * TYRES 0x04, SESSION_ID 0x05, SYSTEM 0x10 (a system command, see
 * system_cmd_ops_t; GET_INFO 0x07 asks for DEVICE_INFO, ENTER_UPDATE 0x08
 * starts update mode, GET_CERT 0x09 asks for DEVICE_CERT), XFER_BEGIN 0x11, XFER_DATA 0x12, XFER_END 0x13,
 * XFER_ABORT 0x14 (the bulk transfer, docs/architecture/firmware-update.md),
 * HEARTBEAT 0xFE.
 * Packets, dash -> host: DEVICE_INFO 0x20, XFER_ACK 0x21, XFER_RESULT 0x22,
 * DEVICE_CERT 0x23. Every type at or above
 * TELEM_PKT_DASH_TO_HOST_MIN (0x20) travels from the dash to the host. On the
 * wire from the dash, frames sit between the dash's text log lines.
 *
 * Version (TELEM_PROTOCOL_MAJOR.TELEM_PROTOCOL_MINOR), reported in DEVICE_INFO:
 * - MINOR: a field appended to the end of a payload, or a new packet type or
 *   system command. Both sides keep working: the reader zero-fills what an
 *   older layout lacks and ignores what a newer one adds.
 * - MAJOR: anything else (a field moved, resized, removed or re-meant, a
 *   changed frame). Minor resets to 0.
 * A dash that never answers GET_INFO with DEVICE_INFO is "pre-1.0".
 */

#ifndef TELEMETRY_PROTOCOL_H
#define TELEMETRY_PROTOCOL_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ── Protocol version (rules in the file comment) ─────────────────────── */

#define TELEM_PROTOCOL_MAJOR 1 /* anything that is not a minor change */
#define TELEM_PROTOCOL_MINOR 2 /* a field appended to a payload, or a new packet type */
/* 1.1: the XFER packets and SYS_CMD_ENTER_UPDATE (#124), bumped with the exporter's
 * update-fw (#125). A dash reporting 1.1 or later can be updated over the link. */
/* 1.2: DEVICE_INFO's license_state and mac, GET_CERT and DEVICE_CERT (#164); the HARDENED flag (#160) and the certificate XFER kind (#165) belong to it too. */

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
	TELEM_PKT_XFER_BEGIN = 0x11,  /**< telemetry_xfer_begin_t */
	TELEM_PKT_XFER_DATA = 0x12,	  /**< telemetry_xfer_data_t, 1..TELEM_XFER_DATA_MAX data bytes */
	TELEM_PKT_XFER_END = 0x13,	  /**< No payload */
	TELEM_PKT_XFER_ABORT = 0x14,  /**< No payload */
	TELEM_PKT_HEARTBEAT = 0xFE,	  /**< Keep-alive, zero-length payload */

	/* Dash -> host: every type from TELEM_PKT_DASH_TO_HOST_MIN up. */
	TELEM_PKT_DEVICE_INFO = 0x20, /**< At boot and on SYS_CMD_GET_INFO */
	TELEM_PKT_XFER_ACK = 0x21,	  /**< telemetry_xfer_ack_t */
	TELEM_PKT_XFER_RESULT = 0x22, /**< telemetry_xfer_result_t */
	TELEM_PKT_DEVICE_CERT = 0x23, /**< telemetry_device_cert_t, on SYS_CMD_GET_CERT */
} telemetry_packet_type_t;

#define TELEM_PKT_DASH_TO_HOST_MIN 0x20 /* types >= this travel from the dash to the host */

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
	SYS_CMD_GET_INFO = 0x07,	  /* no args: the dash answers with DEVICE_INFO */
	SYS_CMD_ENTER_UPDATE = 0x08,  /* u32 baud for the transfer, 0 = stay at 115200 */
	SYS_CMD_GET_CERT = 0x09,	  /* no args: the dash answers with DEVICE_CERT */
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

/* ── Payload: Device info (TELEM_PKT_DEVICE_INFO, dash -> host) ───────── */
#define TELEM_DEVINFO_LAYOUT_AB_OTA 1			 /* layout: two OTA app slots, the table at 0x8000 (#121) */
#define TELEM_DEVINFO_LAYOUT_AB_OTA_KEYS 2		 /* layout: the same slots, nvs_keys, the table at 0x10000 (#157) */
#define TELEM_DEVINFO_FLAG_ROLLED_BACK (1u << 0)	 /* an image was rolled back at this boot */
#define TELEM_DEVINFO_FLAG_PENDING_VERIFY (1u << 1) /* the running image awaits its self-test */
#define TELEM_DEVINFO_FW_VERSION_LEN 32
#define TELEM_DEVINFO_FLAG_HARDENED (1u << 2) /* download mode disabled for good: set by #160 only */
#define TELEM_DEVINFO_MAC_LEN 6
#define TELEM_LICENSE_UNKNOWN 0 /* not reported: a DEVICE_INFO from before 1.2 */
#define TELEM_LICENSE_VALID 1
#define TELEM_LICENSE_MISSING 2	   /* no certificate stored */
#define TELEM_LICENSE_BAD_LENGTH 3 /* the stored blob is not a 108-byte certificate */
#define TELEM_LICENSE_UNKNOWN_VERSION 4
#define TELEM_LICENSE_UNKNOWN_KEY 5
#define TELEM_LICENSE_BAD_SIGNATURE 6
#define TELEM_LICENSE_WRONG_DEVICE 7
#define TELEM_LICENSE_VERIFY_ERROR 8  /* the check could not run or finish */
#define TELEM_LICENSE_STORAGE_ERROR 9 /* NVS did not come up, or the read failed */

typedef struct __attribute__((packed)) {
	uint8_t proto_major; /**< TELEM_PROTOCOL_MAJOR the dash was built with */
	uint8_t proto_minor; /**< TELEM_PROTOCOL_MINOR the dash was built with */
	uint8_t skin_schema; /**< SKIN_SCHEMA_VERSION, the one schema_version the parser accepts */
	uint8_t layout;		 /**< partition layout: TELEM_DEVINFO_LAYOUT_* */
	uint8_t running_slot; /**< 0 = ota_0, 1 = ota_1 */
	uint8_t flags;		  /**< TELEM_DEVINFO_FLAG_* */
	char fw_version[TELEM_DEVINFO_FW_VERSION_LEN]; /**< esp_app_desc_t.version, NUL-padded */
	uint8_t license_state;						   /**< TELEM_LICENSE_* (1.2) */
	uint8_t mac[TELEM_DEVINFO_MAC_LEN];			   /**< factory MAC, eFuse BLOCK1 (1.2); zeros if unreadable */
	/* New fields go here, at the end: a minor version bump. */
} telemetry_device_info_t;

/* ── Payload: Device certificate (TELEM_PKT_DEVICE_CERT, dash -> host) ──
 * The answer to SYS_CMD_GET_CERT: the stored certificate in `parts` frames,
 * part 0 first, each with LEN - TELEM_DEVCERT_HEADER_SIZE data bytes; the host
 * joins them in order. No certificate: one frame, part 0, parts 0, no data. */
#define TELEM_DEVCERT_HEADER_SIZE 2 /* part + parts */
#define TELEM_DEVCERT_DATA_MAX (TELEMETRY_MAX_PAYLOAD - TELEM_DEVCERT_HEADER_SIZE)
typedef struct __attribute__((packed)) {
	uint8_t part;  /**< 0-based */
	uint8_t parts; /**< 0 = no certificate */
	uint8_t data[TELEM_DEVCERT_DATA_MAX];
} telemetry_device_cert_t;

/* ── In the firmware image: the layout it was built for (#157) ────────────
 * Never on the wire. The firmware links it as ESP-IDF's custom app descriptor,
 * at a fixed place in fw.bin: right after esp_app_desc_t. An image boots only
 * on the partition layout it was built for, and an update cannot change the
 * dash's, so a host compares this with DEVICE_INFO's layout before it sends
 * anything. An image without the magic predates it: TELEM_DEVINFO_LAYOUT_AB_OTA. */
#define TELEM_IMAGE_DESC_OFFSET 288			/* image header 24 + segment header 8 + esp_app_desc_t 256 */
#define TELEM_IMAGE_DESC_MAGIC 0x48534144u	/* "DASH" in the file */

typedef struct __attribute__((packed)) {
	uint32_t magic;		 /**< TELEM_IMAGE_DESC_MAGIC */
	uint8_t layout;		 /**< TELEM_DEVINFO_LAYOUT_* the image boots on */
	uint8_t reserved[3]; /**< 0 */
} telemetry_image_desc_t;

/* ── Payloads: bulk transfer (TELEM_PKT_XFER_*) ──────────────────────────
 * One object (a firmware image today, a skin bundle later: a new kind)
 * travels as DATA chunks at increasing offsets. The dash writes it in
 * TELEM_XFER_BLOCK_SIZE blocks and acknowledges each one; the host keeps at
 * most TELEM_XFER_WINDOW_BLOCKS blocks unacknowledged. Sequence, states and
 * the ACK rules: docs/architecture/firmware-update.md.                     */

#define TELEM_XFER_KIND_FIRMWARE 1    /* a signed app image into the inactive OTA slot */
#define TELEM_XFER_KIND_CERTIFICATE 2 /* the device certificate into NVS (#165); other kinds reserved (skin bundle) */
#define TELEM_XFER_CERT_SIZE 108      /* a kind-2 object: the 108-byte certificate v1 (#146) */
#define TELEM_XFER_BLOCK_SIZE 4096 /* bytes per write and per ACK */
#define TELEM_XFER_WINDOW_BLOCKS 2 /* blocks the host may send unacknowledged */
#define TELEM_XFER_TIMEOUT_MS 3000 /* the dash aborts after this long without an XFER frame */
#define TELEM_XFER_DATA_HEADER 4   /* the u32 offset */
#define TELEM_XFER_DATA_MAX (TELEMETRY_MAX_PAYLOAD - TELEM_XFER_DATA_HEADER)
#define TELEM_XFER_VERSION_LEN 16

typedef struct __attribute__((packed)) {
	uint8_t kind;						  /**< TELEM_XFER_KIND_* */
	uint32_t size;						  /**< Total bytes; at most the receiver's capacity */
	uint8_t sha256[32];					  /**< SHA-256 of all size bytes */
	char version[TELEM_XFER_VERSION_LEN]; /**< NUL-padded, for the log */
} telemetry_xfer_begin_t;

typedef struct __attribute__((packed)) {
	uint32_t offset;				   /**< Byte offset of data[0] in the object */
	uint8_t data[TELEM_XFER_DATA_MAX]; /**< LENGTH - TELEM_XFER_DATA_HEADER bytes are used */
} telemetry_xfer_data_t;

typedef struct __attribute__((packed)) {
	uint32_t next_offset; /**< The next offset the dash expects */
	uint32_t block_crc32; /**< telemetry_crc32() of the block just written; 0 in the ACK to BEGIN */
} telemetry_xfer_ack_t;

typedef enum {
	XFER_OK = 0,			/**< Installed; the dash reboots into it */
	XFER_READY = 1,			/**< Update mode entered (the answer to SYS_CMD_ENTER_UPDATE) */
	XFER_ERR_SHA256 = 2,	/**< The received bytes do not hash to BEGIN's sha256 */
	XFER_ERR_SHORT = 3,		/**< END before size bytes arrived */
	XFER_ERR_TOO_LARGE = 4, /**< size is over the receiver's capacity */
	XFER_ERR_RESTARTED = 5, /**< A new BEGIN mid-transfer */
	XFER_ERR_ABORTED = 6,	/**< The host sent ABORT */
	XFER_ERR_TIMEOUT = 7,	/**< TELEM_XFER_TIMEOUT_MS without an XFER frame */
	XFER_ERR_FLASH = 8,		/**< Opening, writing or activating the object failed; err says why */
	XFER_ERR_IMAGE = 9,		/**< The receiver rejected the object (header, signature; for a certificate the licence check); err says why */
	XFER_ERR_PROTOCOL = 10, /**< A malformed request: unknown kind, size 0, short payload, data past size, bad baud */
} xfer_status_t;

typedef struct __attribute__((packed)) {
	uint8_t status; /**< xfer_status_t */
	int32_t err;	/**< esp_err_t behind XFER_ERR_FLASH / XFER_ERR_IMAGE, else 0. For TELEM_XFER_KIND_CERTIFICATE,
						 *   XFER_ERR_IMAGE's err is the TELEM_LICENSE_* reason (3..8), never 0 */
} telemetry_xfer_result_t;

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
TELEMETRY_STATIC_ASSERT(sizeof(telemetry_device_info_t) <= TELEMETRY_MAX_PAYLOAD, "device info payload too large");
TELEMETRY_STATIC_ASSERT(sizeof(telemetry_device_cert_t) <= TELEMETRY_MAX_PAYLOAD, "device cert payload too large");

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
#define TELEM_DEVINFO_MIN_PAYLOAD 38 /* up to fw_version: protocol 1.0 and 1.1 */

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
TELEMETRY_STATIC_ASSERT(offsetof(telemetry_device_info_t, license_state) == TELEM_DEVINFO_MIN_PAYLOAD,
						"device info fields before license_state moved");
TELEMETRY_STATIC_ASSERT(sizeof(telemetry_device_info_t) == 45, "device info layout changed: append, then update this");
TELEMETRY_STATIC_ASSERT(sizeof(telemetry_device_cert_t) == TELEMETRY_MAX_PAYLOAD,
						"device cert must fill the payload cap");
TELEMETRY_STATIC_ASSERT(sizeof(telemetry_xfer_begin_t) == 53, "xfer begin layout changed");
TELEMETRY_STATIC_ASSERT(sizeof(telemetry_xfer_data_t) == TELEMETRY_MAX_PAYLOAD, "xfer data must fill the payload cap");
TELEMETRY_STATIC_ASSERT(sizeof(telemetry_xfer_ack_t) == 8, "xfer ack layout changed");
TELEMETRY_STATIC_ASSERT(sizeof(telemetry_xfer_result_t) == 5, "xfer result layout changed");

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

/* ── CRC-32 ──────────────────────────────────────────────────────────── */

/**
 * @brief CRC-32/ISO-HDLC (zlib's crc32: reflected poly 0xEDB88320, init and
 *        xorout 0xFFFFFFFF). What an XFER ACK carries for each block.
 * @param data  Pointer to byte buffer; may be NULL when @p len is 0.
 * @param len   Number of bytes.
 * @return      CRC-32 value; 0 for no bytes.
 */
static inline uint32_t telemetry_crc32(const uint8_t *data, size_t len) {
	uint32_t crc = 0xFFFFFFFFu;
	for (size_t i = 0; i < len; i++) {
		crc ^= data[i];
		for (uint8_t bit = 0; bit < 8; bit++) {
			crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
		}
	}
	return crc ^ 0xFFFFFFFFu;
}

/* ── Frame builder ───────────────────────────────────────────────────── */

/**
 * @brief Pack one frame: START(2) TYPE LENGTH PAYLOAD CRC8.
 * @param type     Packet type (telemetry_packet_type_t).
 * @param payload  @p len bytes; may be NULL when @p len is 0.
 * @param len      Payload length, 0..TELEMETRY_MAX_PAYLOAD.
 * @param out      Destination buffer.
 * @param out_size Size of @p out; TELEMETRY_MAX_FRAME_SIZE always fits.
 * @return         Bytes written, or 0 (and @p out untouched) when @p len is
 *                 over TELEMETRY_MAX_PAYLOAD or the frame does not fit @p out.
 */
static inline size_t telemetry_frame_build(uint8_t type, const void *payload, uint8_t len, uint8_t *out,
										   size_t out_size) {
	const size_t frame_len = (size_t)TELEMETRY_HEADER_SIZE + len + TELEMETRY_CRC_SIZE;
	if (len > TELEMETRY_MAX_PAYLOAD || out == NULL || out_size < frame_len || (len > 0 && payload == NULL)) {
		return 0;
	}
	const uint8_t *src = (const uint8_t *)payload;
	out[0] = TELEMETRY_START_BYTE_1;
	out[1] = TELEMETRY_START_BYTE_2;
	out[2] = type;
	out[3] = len;
	for (uint8_t i = 0; i < len; i++) {
		out[TELEMETRY_HEADER_SIZE + i] = src[i];
	}
	out[TELEMETRY_HEADER_SIZE + len] = telemetry_crc8(&out[2], (uint8_t)(2 + len));
	return frame_len;
}

#ifdef __cplusplus
}
#endif

#endif /* TELEMETRY_PROTOCOL_H */