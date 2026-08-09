/**
 * @file telemetry_consumer.h
 * @brief Serial telemetry consumer — byte-by-byte state-machine parser.
 *
 * Usage:
 *   1. Call telemetry_consumer_init() once at startup.
 *   2. For every byte received from UART/serial, call
 *      telemetry_consumer_feed_byte().
 *   3. After feeding bytes, call telemetry_consumer_take_dirty to read
 *		and clear the dirty mask
 *
 * The consumer is intentionally decoupled from any UART driver — you
 * push bytes in; it gives you typed structs out.
 */

#ifndef TELEMETRY_CONSUMER_H
#define TELEMETRY_CONSUMER_H

#include "telemetry_protocol.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ── Consumer status codes ────────────────────────────────────────────── */

typedef enum {
	TELEM_OK = 0,			/**< Byte accepted, no packet yet           */
	TELEM_PACKET_READY,		/**< A complete, valid packet was decoded   */
	TELEM_ERR_CRC,			/**< CRC mismatch — packet discarded       */
	TELEM_ERR_OVERFLOW,		/**< Payload length exceeds max             */
	TELEM_ERR_UNKNOWN_TYPE, /**< Valid frame but unrecognized type      */
} telemetry_status_t;

/* Dirty bits - one per group; OR'd into the mask when the packet arrives. */
#define DIRTY_POWERTRAIN (1u << 0)
#define DIRTY_SESSION (1u << 1)
#define DIRTY_ELECTRONICS (1u << 2)
#define DIRTY_TYRES (1u << 3)
#define DIRTY_SESSION_INFO (1u << 4)

/* ── Snapshot: aggregated view of all latest telemetry data ────────────
 * Each field group has a `_valid` flag that becomes true once the first
 * packet of that type has been successfully received.                   */

typedef struct {
	/* Session ID*/
	telemetry_session_id_t session_id;
	bool session_id_valid;
	uint32_t session_id_update_count;

	/* Tyres */
	telemetry_tyres_t tyres;
	bool tyres_valid;
	uint32_t tyres_update_count;

	/* Dashboard */
	telemetry_powertrain_t powertrain;
	bool powertrain_valid;
	uint32_t powertrain_update_count;

	/* Timing */
	telemetry_session_t session;
	bool session_valid;
	uint32_t session_update_count;

	/* Electronics */
	telemetry_electronics_t electronics;
	bool electronics_valid;
	uint32_t electronics_update_count;

	/* General stats */
	uint32_t packets_received;
	uint32_t packets_errors;
} telemetry_snapshot_t;

/* ── Public API ───────────────────────────────────────────────────────── */

/**
 * @brief  Initialise (or reset) the consumer state.
 *         Must be called before feeding any bytes.
 */
void telemetry_consumer_init(void);

/**
 * @brief  Feed a single byte from the serial port.
 * @param  byte  The received byte.
 * @return Status code — TELEM_PACKET_READY when a full packet was decoded.
 */
telemetry_status_t telemetry_consumer_feed_byte(uint8_t byte);

/** @brief Atomically read and clear the dirty mask.
 *  @return OR of TELEM_DIRTY_* for groups updated since the last call.
 */
uint32_t telemetry_consumer_take_dirty(void);

/**
 * @brief  Get a read-only pointer to the latest telemetry snapshot.
 * @warning This returns a direct pointer without mutex protection!
 *          Prefer using get_dashboard() or get_timing() for thread-safe
 *          access. If you must use this pointer, manually protect access
 *          with synchronization.
 */
const telemetry_snapshot_t *telemetry_consumer_get_snapshot(void);

/**
 * @brief  Copy the latest powertrain data into the provided struct.
 * @param  out  Destination struct (must not be NULL).
 * @return true if valid data was copied, false if no powertrain
 *         packet has been received yet.
 */
bool telemetry_consumer_get_powertrain(telemetry_powertrain_t *out);

/**
 * @brief  Copy the latest session data into the provided struct.
 * @param  out  Destination struct (must not be NULL).
 * @return true if valid data was copied, false if no session
 *         packet has been received yet.
 */
bool telemetry_consumer_get_session(telemetry_session_t *out);

/**
 * @brief  Copy the latest electronics data into the provided struct.
 * @param  out  Destination struct (must not be NULL).
 * @return true if valid data was copied, false if no electronics
 *         packet has been received yet.
 */
bool telemetry_consumer_get_electronics(telemetry_electronics_t *out);

/**
 * @brief  Copy the latest session_id data into the provided struct.
 * @param  out  Destination struct (must not be NULL).
 * @return true if valid data was copied, false if no electronics
 *         packet has been received yet.
 */
bool telemetry_consumer_get_session_id(telemetry_session_id_t *out);

/**
 * @brief  Copy the latest tyres data into the provided struct.
 * @param  out  Destination struct (must not be NULL).
 * @return true if valid data was copied, false if no electronics
 *         packet has been received yet.
 */
bool telemetry_consumer_get_tyres(telemetry_tyres_t *out);

#ifdef __cplusplus
}
#endif

#endif /* TELEMETRY_CONSUMER_H */
