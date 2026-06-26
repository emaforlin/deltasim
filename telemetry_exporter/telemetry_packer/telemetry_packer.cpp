/**
 * @file telemetry_packer.cpp
 * @brief Implementation of data curation, preprocessing, and packaging.
 */

#include "telemetry_packer.h"
#include <cmath>
#include <cstring>

/* ── Helpers ─────────────────────────────────────────────────────────────── */

template <typename T>
static inline T clamp(T value, T lo, T hi) {
    return (value < lo) ? lo : (value > hi) ? hi : value;
}

static inline uint8_t float_to_pct(float v) {
    return static_cast<uint8_t>(clamp(static_cast<int>(std::round(v * 100.0f)), 0, 100));
}

/* ── Curation + Preprocessing ────────────────────────────────────────────── */

telemetry_powertrain_t CuratePowertrain(const NormalizedTelemetry& t) {
    telemetry_powertrain_t pkt;
    std::memset(&pkt, 0, sizeof(pkt));
    
    pkt.rpm = static_cast<uint16_t>(clamp(t.rpm, 0, 20000));
    pkt.gear = static_cast<int8_t>(t.gear);
    pkt.speed_kph = t.speed;
    pkt.fuel_kg = t.fuel;
    pkt.water_temp_c = t.water_temp;
    pkt.throttle_pct = float_to_pct(t.throttle);
    pkt.brake_pct = float_to_pct(t.brake);
    pkt.clutch_pct = float_to_pct(t.clutch);
    
    return pkt;
}

telemetry_session_t CurateSession(const NormalizedTelemetry& t) {
    telemetry_session_t pkt;
    std::memset(&pkt, 0, sizeof(pkt));
    
    pkt.current_lap_time_ms = t.current_lap_time_ms;
    pkt.best_lap_time_ms = t.best_lap_time_ms;
    pkt.last_lap_time_ms = t.last_lap_time_ms;
    pkt.current_lap = static_cast<uint16_t>(t.current_lap);
    pkt.total_laps = static_cast<uint16_t>(t.total_laps);
    pkt.position = static_cast<int16_t>(t.position);
    pkt.total_cars = static_cast<int16_t>(t.total_cars);
    pkt.track_status = static_cast<uint8_t>(t.track_status);
    
    return pkt;
}

telemetry_electronics_t CurateElectronics(const NormalizedTelemetry& t) {
    telemetry_electronics_t pkt;
    std::memset(&pkt, 0, sizeof(pkt));
    
    pkt.abs_level = static_cast<uint8_t>(t.abs_level);
    pkt.tc_level = static_cast<uint8_t>(t.tc_level);
    pkt.engine_map = static_cast<uint8_t>(t.engine_map);
    
    uint8_t flags = 0;
    if (t.pit_limiter) flags |= TELEM_FLAG_PIT_LIMITER;
    if (t.abs_active)  flags |= TELEM_FLAG_ABS_ACTIVE;
    if (t.tc_active)   flags |= TELEM_FLAG_TC_ACTIVE;
    if (t.ignition)    flags |= TELEM_FLAG_IGNITION;
    if (t.starter)     flags |= TELEM_FLAG_STARTER;
    // (Other flags like DRS or Headlights could be added to NormalizedTelemetry if needed)
    
    pkt.flags = flags;
    
    return pkt;
}

/* ── Packaging / Framing ─────────────────────────────────────────────────── */

bool PackPacket(telemetry_packet_type_t type,
                 const void* payload,
                 uint8_t payload_len,
                 uint8_t* out_buf,
                 size_t* out_len)
{
    if (payload_len > TELEMETRY_MAX_PAYLOAD) {
        return false;
    }

    size_t idx = 0;
    out_buf[idx++] = TELEMETRY_START_BYTE_1;
    out_buf[idx++] = TELEMETRY_START_BYTE_2;
    out_buf[idx++] = static_cast<uint8_t>(type);
    out_buf[idx++] = payload_len;

    if (payload_len > 0 && payload != nullptr) {
        std::memcpy(&out_buf[idx], payload, payload_len);
        idx += payload_len;
    }

    uint8_t crc = telemetry_crc8(&out_buf[2], 2 + payload_len);
    out_buf[idx++] = crc;
    *out_len = idx;
    return true;
}

/* ── Convenience builders ────────────────────────────────────────────────── */

bool BuildPowertrainPacket(const NormalizedTelemetry& t, uint8_t* out_buf, size_t* out_len) {
    telemetry_powertrain_t pkt = CuratePowertrain(t);
    return PackPacket(TELEM_PKT_POWERTRAIN, &pkt, sizeof(pkt), out_buf, out_len);
}

bool BuildSessionPacket(const NormalizedTelemetry& t, uint8_t* out_buf, size_t* out_len) {
    telemetry_session_t pkt = CurateSession(t);
    return PackPacket(TELEM_PKT_SESSION, &pkt, sizeof(pkt), out_buf, out_len);
}

bool BuildElectronicsPacket(const NormalizedTelemetry& t, uint8_t* out_buf, size_t* out_len) {
    telemetry_electronics_t pkt = CurateElectronics(t);
    return PackPacket(TELEM_PKT_ELECTRONICS, &pkt, sizeof(pkt), out_buf, out_len);
}

bool BuildHeartbeatPacket(uint8_t* out_buf, size_t* out_len) {
    return PackPacket(TELEM_PKT_HEARTBEAT, nullptr, 0, out_buf, out_len);
}
