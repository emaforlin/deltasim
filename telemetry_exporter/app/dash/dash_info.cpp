#include "dash_info.h"

#include <algorithm>
#include <cstring>
#include <iterator>

std::optional<DashDeviceInfo> ParseDeviceInfo(const uint8_t* payload, size_t len) {
    if (payload == nullptr || len < TELEM_DEVINFO_MIN_PAYLOAD) {
        return std::nullopt;
    }
    telemetry_device_info_t wire{};
    std::memcpy(&wire, payload, std::min(len, sizeof(wire)));

    DashDeviceInfo info;
    info.proto_major = wire.proto_major;
    info.proto_minor = wire.proto_minor;
    info.skin_schema = wire.skin_schema;
    info.layout = wire.layout;
    info.running_slot = wire.running_slot;
    info.flags = wire.flags;
    // NUL-padded, but not trusted to be terminated.
    info.fw_version.assign(wire.fw_version, strnlen(wire.fw_version, sizeof(wire.fw_version)));
    if (len >= sizeof(wire)) {  // the 1.2 identity, read only whole
        info.license_state = wire.license_state;
        std::copy(std::begin(wire.mac), std::end(wire.mac), info.mac.begin());
    }
    return info;
}

const char* DashLicenseName(uint8_t license_state) {
    switch (license_state) {
        case TELEM_LICENSE_VALID:
            return "valid";
        case TELEM_LICENSE_MISSING:
            return "missing";
        case TELEM_LICENSE_BAD_LENGTH:
            return "bad_length";
        case TELEM_LICENSE_UNKNOWN_VERSION:
            return "unknown_version";
        case TELEM_LICENSE_UNKNOWN_KEY:
            return "unknown_key";
        case TELEM_LICENSE_BAD_SIGNATURE:
            return "bad_signature";
        case TELEM_LICENSE_WRONG_DEVICE:
            return "wrong_device";
        case TELEM_LICENSE_VERIFY_ERROR:
            return "verify_error";
        case TELEM_LICENSE_STORAGE_ERROR:
            return "storage_error";
        default:
            return "unknown";
    }
}

std::string FormatDashInfo(const DashDeviceInfo& info) {
    return "dash: fw " + info.fw_version + ", protocol " + std::to_string(info.proto_major) + "." +
           std::to_string(info.proto_minor) + ", licence " + DashLicenseName(info.license_state);
}

void InstallWatch::Start(Ms now) {
    m_active = true;
    m_deadline = now + kInstallVerdictTimeout;
    m_next_ask = now + kInstallAskEvery;
    m_pending_version.reset();
}

std::optional<InstallReport> InstallWatch::OnDeviceInfo(const DashDeviceInfo& info) {
    if (!m_active) {
        return std::nullopt;
    }
    /* First: an image still to be judged is no verdict, whatever else is set. */
    if (info.flags & TELEM_DEVINFO_FLAG_PENDING_VERIFY) {
        m_pending_version = info.fw_version;
        return std::nullopt;
    }
    m_active = false;
    if (info.flags & TELEM_DEVINFO_FLAG_ROLLED_BACK) {
        return InstallReport{false, "rolled back to " + info.fw_version};
    }
    return InstallReport{true, "installed " + info.fw_version + " on ota_" + std::to_string(info.running_slot)};
}

std::optional<InstallReport> InstallWatch::Tick(Ms now) {
    if (!m_active || now < m_deadline) {
        return std::nullopt;
    }
    m_active = false;
    if (m_pending_version) {
        return InstallReport{false, "no self-test verdict within 30 s of the reboot: the dash last reported " +
                                        *m_pending_version + ", still pending, and may yet roll back"};
    }
    return InstallReport{false, "no DEVICE_INFO within 30 s of the reboot; what the dash runs is unknown"};
}

bool InstallWatch::TakeAskDue(Ms now) {
    if (!m_active || now < m_next_ask) {
        return false;
    }
    m_next_ask = now + kInstallAskEvery;
    return true;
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
