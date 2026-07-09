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

#include "core/normalized_telemetry.h"
#include "telemetry_protocol.h"

/* Maximum size of a fully framed packet:
   HEADER(4) + MAX_PAYLOAD(240) + CRC(1) = 245                              */
#define TELEMETRY_MAX_FRAME_SIZE \
  (TELEMETRY_HEADER_SIZE + TELEMETRY_MAX_PAYLOAD + TELEMETRY_CRC_SIZE)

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
bool PackPacket(telemetry_packet_type_t type, const void* payload,
                uint8_t payload_len, uint8_t* out_buf, size_t* out_len);

/* ── Convenience builders ────────────────────────────────────────────────── */

bool BuildPowertrainPacket(const NormalizedTelemetry& t, uint8_t* out_buf,
                           size_t* out_len);
bool BuildSessionPacket(const NormalizedTelemetry& t, uint8_t* out_buf,
                        size_t* out_len);
bool BuildElectronicsPacket(const NormalizedTelemetry& t, uint8_t* out_buf,
                            size_t* out_len);

bool BuildHeartbeatPacket(uint8_t* out_buf, size_t* out_len);

bool BuildSessionIdPacket(const NormalizedTelemetry& t, uint8_t* out_buf, size_t* out_len);

bool BuildTyresPacket(const NormalizedTelemetry& t, uint8_t* out_buf, size_t* out_len);

#endif /* TELEMETRY_PACKER_H */
