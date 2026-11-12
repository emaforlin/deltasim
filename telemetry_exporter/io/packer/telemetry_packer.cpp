/**
 * @file telemetry_packer.cpp
 * @brief Implementation of data curation, preprocessing, and packaging.
 */

#include "telemetry_packer.h"

#include <cmath>
#include <cstdint>
#include <cstring>

/* ── Helpers ─────────────────────────────────────────────────────────────── */

template <typename T>
static inline T clamp(T value, T lo, T hi) {
    return (value < lo) ? lo : (value > hi) ? hi : value;
}

static inline uint8_t float_to_pct(float v) {
    return static_cast<uint8_t>(clamp(static_cast<int>(std::round(v * 100.0f)), 0, 100));
}

/* A time the game does not have arrives as a negative placeholder, 0, or one
 * far longer than any lap (ACC). Each leaves as TELEM_TIME_NONE: a negative
 * would otherwise wrap and show on the dash as 71582:47.295. */
static inline uint32_t curate_time_ms(int ms) {
    if (ms <= 0 || static_cast<uint32_t>(ms) > TELEM_TIME_MAX_MS) {
        return TELEM_TIME_NONE;
    }
    return static_cast<uint32_t>(ms);
}

/* Portable, bounded string copy. Copies at most (dst_size - 1) bytes from a
 * fixed-size source field and always null-terminates. Avoids strncpy_s (which
 * only exists on MSVC) and strncpy (which trips MSVC's C4996 deprecation),
 * so it compiles warning-free on both Windows and Linux. */
static inline void safe_copy_str(char* dst, size_t dst_size, const char* src, size_t src_size) {
    if (dst_size == 0) {
        return;
    }
    size_t limit = (src_size < dst_size - 1) ? src_size : dst_size - 1;
    size_t i = 0;
    for (; i < limit && src[i] != '\0'; ++i) {
        dst[i] = src[i];
    }
    dst[i] = '\0';
}

/* ── Curation + Preprocessing ────────────────────────────────────────────── */

telemetry_powertrain_t CuratePowertrain(const NormalizedTelemetry& t) {
    telemetry_powertrain_t pkt;
    std::memset(&pkt, 0, sizeof(pkt));

    pkt.rpm = static_cast<uint16_t>(clamp(t.rpm, 0, 20000));
    pkt.gear = static_cast<int8_t>(t.gear);
    pkt.speed = t.speed;
    pkt.fuel_remaining = t.fuel_remaining;
    pkt.fuel_per_lap = t.fuel_per_lap;
    pkt.fuel_used = t.fuel_used;
    pkt.laps_remaining_on_fuel = t.laps_remaining_on_fuel;
    pkt.water_temp = t.water_temp;
    pkt.oil_temp = t.oil_temp;
    pkt.throttle_pct = float_to_pct(t.throttle);
    pkt.brake_pct = float_to_pct(t.brake);
    pkt.clutch_pct = float_to_pct(t.clutch);

    return pkt;
}

telemetry_session_t CurateSession(const NormalizedTelemetry& t) {
    telemetry_session_t pkt;
    std::memset(&pkt, 0, sizeof(pkt));

    pkt.current_lap_time_ms = curate_time_ms(t.current_lap_time_ms);
    pkt.best_lap_time_ms = curate_time_ms(t.best_lap_time_ms);
    pkt.last_lap_time_ms = curate_time_ms(t.last_lap_time_ms);
    pkt.current_sector_time_ms = curate_time_ms(t.current_sector_time_ms);
    pkt.last_sector_time_ms = curate_time_ms(t.last_sector_time_ms);
    pkt.predicted_lap_time_ms = curate_time_ms(t.predicted_lap_time_ms);
    /* delta_time_ms is int in NormalizedTelemetry but int16_t on the wire; a
     * driver far off the reference lap would otherwise wrap to a nonsense sign. */
    pkt.delta_time_ms = static_cast<int16_t>(clamp(t.delta_time_ms, -32768, 32767));
    pkt.current_lap = static_cast<uint16_t>(t.current_lap);
    pkt.total_laps = t.total_laps > 0 ? static_cast<uint16_t>(clamp(t.total_laps, 1, 65535))
                                      : static_cast<uint16_t>(TELEM_COUNT_NONE);
    pkt.position = static_cast<int16_t>(t.position);
    pkt.total_cars = static_cast<int16_t>(t.total_cars);

    return pkt;
}

telemetry_electronics_t CurateElectronics(const NormalizedTelemetry& t) {
    telemetry_electronics_t pkt;
    std::memset(&pkt, 0, sizeof(pkt));

    pkt.abs_level = static_cast<uint8_t>(t.abs_level);
    pkt.tc_level = static_cast<uint8_t>(t.tc_level);
    pkt.tc_cut = static_cast<uint8_t>(clamp(t.tc_cut, 0, 255));
    pkt.engine_map = static_cast<uint8_t>(t.engine_map);
    pkt.brake_temp[0] = t.brake_temp[0];
    pkt.brake_temp[1] = t.brake_temp[1];
    pkt.brake_temp[2] = t.brake_temp[2];
    pkt.brake_temp[3] = t.brake_temp[3];

    uint8_t flags = 0;
    if (t.pit_limiter) flags |= TELEM_FLAG_PIT_LIMITER;
    if (t.abs_working) flags |= TELEM_FLAG_ABS_ACTIVE;
    if (t.tc_working) flags |= TELEM_FLAG_TC_ACTIVE;
    if (t.ignition) flags |= TELEM_FLAG_IGNITION;
    if (t.starter_engaged) flags |= TELEM_FLAG_STARTER;
    if (t.headlights_on) flags |= TELEM_FLAG_HEADLIGHTS;
    if (t.flashing_headlights) flags |= TELEM_FLAG_FLASH_HEADLIGHTS;

    pkt.flags = flags;

    return pkt;
}

telemetry_session_id_t CurateSessionId(const NormalizedTelemetry& t) {
    telemetry_session_id_t pkt;
    std::memset(&pkt, 0, sizeof(pkt));

    safe_copy_str(pkt.track_name, sizeof(pkt.track_name), t.track_name, sizeof(t.track_name));
    safe_copy_str(pkt.car_model, sizeof(pkt.car_model), t.car_model, sizeof(t.car_model));
    /* A value outside the enum (a game's own type the provider did not map)
     * goes out as no value, never as a number no skin knows. */
    pkt.session_type = (t.session_type >= SESSION_PRACTICE && t.session_type <= SESSION_HOTLAP)
                           ? static_cast<uint8_t>(t.session_type)
                           : static_cast<uint8_t>(TELEM_ENUM_NONE);

    return pkt;
}

telemetry_tyres_t CurateTyres(const NormalizedTelemetry& t) {
    telemetry_tyres_t pkt;
    std::memset(&pkt, 0, sizeof(pkt));

    pkt.tyre_pressure[0] = t.tyre_pressure[0];
    pkt.tyre_pressure[1] = t.tyre_pressure[1];
    pkt.tyre_pressure[2] = t.tyre_pressure[2];
    pkt.tyre_pressure[3] = t.tyre_pressure[3];

    pkt.tyre_temp[0] = t.tyre_temp[0];
    pkt.tyre_temp[1] = t.tyre_temp[1];
    pkt.tyre_temp[2] = t.tyre_temp[2];
    pkt.tyre_temp[3] = t.tyre_temp[3];

    pkt.tyre_compound = (t.tyre_compound >= TYRE_SLICKS && t.tyre_compound <= TYRE_INTERMEDIATE)
                            ? static_cast<uint8_t>(t.tyre_compound)
                            : static_cast<uint8_t>(TELEM_ENUM_NONE);

    return pkt;
}

/* ── Packaging / Framing ─────────────────────────────────────────────────── */

bool PackPacket(telemetry_packet_type_t type, const void* payload, uint8_t payload_len, uint8_t* out_buf,
                size_t* out_len) {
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

bool BuildSessionIdPacket(const NormalizedTelemetry& t, uint8_t* out_buf, size_t* out_len) {
    telemetry_session_id_t pkt = CurateSessionId(t);
    return PackPacket(TELEM_PKT_SESSION_ID, &pkt, sizeof(pkt), out_buf, out_len);
}

bool BuildTyresPacket(const NormalizedTelemetry& t, uint8_t* out_buf, size_t* out_len) {
    telemetry_tyres_t pkt = CurateTyres(t);
    return PackPacket(TELEM_PKT_TYRES, &pkt, sizeof(pkt), out_buf, out_len);
}

bool BuildSystemCommandPacket(system_cmd_ops_t cmd, uint8_t seq, const void* args, uint8_t arg_len, uint8_t* out_buf,
                              size_t* out_len) {
    if (arg_len > TELEM_CMD_MAX_ARGS) return false;
    if (arg_len > 0 && args == nullptr) return false;

    telemetry_system_command_t payload;
    std::memset(&payload, 0, sizeof(payload));

    payload.command = static_cast<uint8_t>(cmd);
    payload.seq = seq;
    if (arg_len > 0) std::memcpy(payload.args, args, arg_len);

    /* LEN is header+args, never sizeof(payload): the consumer derives the arg
     * count as LEN - TELEM_CMD_HEADER_SIZE. */
    return PackPacket(TELEM_PKT_SYSTEM, &payload, static_cast<uint8_t>(TELEM_CMD_HEADER_SIZE + arg_len), out_buf,
                      out_len);
}
