#include "dash_info.h"

#include <cstring>

#include "telemetry_protocol.h"

std::optional<DashDeviceInfo> ParseDeviceInfo(const uint8_t* payload, size_t len) {
    if (payload == nullptr || len < sizeof(telemetry_device_info_t)) {
        return std::nullopt;
    }
    telemetry_device_info_t wire;
    std::memcpy(&wire, payload, sizeof(wire));

    DashDeviceInfo info;
    info.proto_major = wire.proto_major;
    info.proto_minor = wire.proto_minor;
    info.skin_schema = wire.skin_schema;
    info.layout = wire.layout;
    info.running_slot = wire.running_slot;
    info.flags = wire.flags;
    // NUL-padded, but not trusted to be terminated.
    info.fw_version.assign(wire.fw_version, strnlen(wire.fw_version, sizeof(wire.fw_version)));
    return info;
}

std::string FormatDashInfo(const DashDeviceInfo& info) {
    return "dash: fw " + info.fw_version + ", protocol " + std::to_string(info.proto_major) + "." +
           std::to_string(info.proto_minor);
}

void DashInfoTracker::OnPortOpened() {
    m_state = State::kWaiting;
    m_ticks_waited = 0;
    m_last.reset();
    m_status.clear();
}

std::optional<std::string> DashInfoTracker::OnDeviceInfo(const DashDeviceInfo& info) {
    if (m_state == State::kKnown && m_last == info) {
        return std::nullopt;
    }
    m_state = State::kKnown;
    m_last = info;
    m_status = FormatDashInfo(info);
    return m_status;
}

std::optional<std::string> DashInfoTracker::Tick() {
    if (m_state != State::kWaiting) {
        return std::nullopt;
    }
    if (++m_ticks_waited < kDashInfoTimeoutTicks) {
        return std::nullopt;
    }
    m_state = State::kUnknown;
    m_status = kDashUnknownText;
    return m_status;
}
