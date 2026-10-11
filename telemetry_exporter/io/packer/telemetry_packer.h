/**
 * @file telemetry_packer.h
 * @brief Curation, preprocessing and packaging of normalzied telemetry data
 *        into serial telemetry protocol packets.
 *
 * Pipeline:  NormalizedTelemetry ──▶ curate ──▶ preprocess ──▶ pack ──▶ byte[]
 */

#ifndef TELEMETRY_PACKER_H
#define TELEMETRY_PACKER_H

#include <cstddef>

#include "common/normalized_telemetry.h"
#include "telemetry_protocol.h"

/* Maximum size of a fully framed packet:
   HEADER(4) + MAX_PAYLOAD(64) + CRC(1) = 69                                */
#define TELEMETRY_MAX_FRAME_SIZE (TELEMETRY_HEADER_SIZE + TELEMETRY_MAX_PAYLOAD + TELEMETRY_CRC_SIZE)

/* ── Curation + Preprocessing ────────────────────────────────────────────── */

telemetry_powertrain_t CuratePowertrain(const NormalizedTelemetry& t);
telemetry_session_t CurateSession(const NormalizedTelemetry& t);
telemetry_electronics_t CurateElectronics(const NormalizedTelemetry& t);
telemetry_tyres_t CurateTyres(const NormalizedTelemetry& t);
telemetry_session_id_t CurateSessionId(const NormalizedTelemetry& t);

/* ── Packaging / Framing ─────────────────────────────────────────────────── */

/**
 * @brief Frame an arbitrary payload into a serial telemetry packet.
 */
bool PackPacket(telemetry_packet_type_t type, const void* payload, uint8_t payload_len, uint8_t* out_buf,
                size_t* out_len);

/* ── Convenience builders ────────────────────────────────────────────────── */

bool BuildPowertrainPacket(const NormalizedTelemetry& t, uint8_t* out_buf, size_t* out_len);
bool BuildSessionPacket(const NormalizedTelemetry& t, uint8_t* out_buf, size_t* out_len);
bool BuildElectronicsPacket(const NormalizedTelemetry& t, uint8_t* out_buf, size_t* out_len);

bool BuildHeartbeatPacket(uint8_t* out_buf, size_t* out_len);

bool BuildSessionIdPacket(const NormalizedTelemetry& t, uint8_t* out_buf, size_t* out_len);

bool BuildTyresPacket(const NormalizedTelemetry& t, uint8_t* out_buf, size_t* out_len);

/**
 * @brief Frame a system control command (TELEM_PKT_SYSTEM) for the dash.
 *
 * Payload is [COMMAND][SEQ][ARGS...]; the dash derives the arg count from the
 * frame LENGTH. Exactly `arg_len` bytes are read from `args`, so the caller
 * must supply that many -- a spec'd char[32] means a real 32-byte buffer, not
 * a shorter literal. `args` may be nullptr when `arg_len` is 0. Returns false
 * if `arg_len` exceeds TELEM_CMD_MAX_ARGS, and writes nothing in that case.
 * `out_buf` must hold TELEMETRY_MAX_FRAME_SIZE bytes.
 *
 * The caller owns `seq`, and should seed it from a random or persisted value
 * at start-up rather than from 0. The dash remembers the last few accepted
 * (COMMAND, SEQ) pairs and has no way to tell a restarted exporter from the
 * same one still running, so a counter that always restarts at 0 can have its
 * first commands silently dropped as repeats of the previous session's.
 * There is no ACK path, so a command is sent 2-3 times
 * back-to-back; every one of those retransmits must carry the SAME seq, which
 * is what lets the dash drop the repeats. Bump it for the next command --
 * reusing a seq would make that command look like a repeat and be discarded.
 */
bool BuildSystemCommandPacket(system_cmd_ops_t cmd, uint8_t seq, const void* args, uint8_t arg_len, uint8_t* out_buf,
                              size_t* out_len);

#endif /* TELEMETRY_PACKER_H */
