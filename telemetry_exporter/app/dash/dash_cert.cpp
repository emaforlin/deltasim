#include "dash_cert.h"

#include <algorithm>

/* OnDashAnnounced() asks a dash at 1.2 or later; after a major bump the minor restarts at 0. */
static_assert(TELEM_PROTOCOL_MAJOR == 1, "revisit the protocol version rule in DashCertTracker::OnDashAnnounced()");

namespace {
constexpr const char* kDiscarded = "dash: certificate discarded: ";
}

std::string DashCertTracker::Discard(const std::string& reason) {
    Reset();
    return kDiscarded + reason;
}

bool DashCertTracker::OnDashAnnounced(const DashDeviceInfo& info) {
    Reset();
    m_waiting = info.proto_major == 1 && info.proto_minor >= 2;
    return m_waiting;
}

std::optional<std::string> DashCertTracker::OnDeviceCert(const uint8_t* payload, size_t len) {
    if (!m_waiting) {
        return std::nullopt;
    }
    if (payload == nullptr || len < TELEM_DEVCERT_HEADER_SIZE) {
        return Discard("DEVICE_CERT too short (" + std::to_string(payload == nullptr ? 0 : len) + " bytes)");
    }
    const uint8_t part = payload[0];
    const uint8_t parts = payload[1];
    const size_t data_len = len - TELEM_DEVCERT_HEADER_SIZE;

    if (m_next_part > 0 && parts != m_parts) {
        return Discard("the part count changed from " + std::to_string(m_parts) + " to " + std::to_string(parts));
    }
    if (part == 0 && parts == 0) {
        if (data_len == 0) {  // the empty answer: the dash has no certificate
            Reset();
            return std::nullopt;
        }
        return Discard("part 0 of 0");
    }
    if (part >= parts) {
        return Discard("part " + std::to_string(part) + " of " + std::to_string(parts));
    }
    if (part < m_next_part) {
        return Discard("part " + std::to_string(part) + " repeated");
    }
    if (part > m_next_part) {
        return Discard("part " + std::to_string(m_next_part) + " missing");
    }
    m_bytes.insert(m_bytes.end(), payload + TELEM_DEVCERT_HEADER_SIZE, payload + len);
    if (m_bytes.size() > TELEM_XFER_CERT_SIZE) {
        return Discard("longer than " + std::to_string(TELEM_XFER_CERT_SIZE) + " bytes");
    }
    m_parts = parts;
    m_next_part++;
    if (m_next_part < m_parts) {
        return std::nullopt;
    }
    if (m_bytes.size() != TELEM_XFER_CERT_SIZE) {
        return Discard(std::to_string(m_bytes.size()) + " bytes, not " + std::to_string(TELEM_XFER_CERT_SIZE));
    }
    DashCertificate whole{};
    std::copy(m_bytes.begin(), m_bytes.end(), whole.begin());
    Reset();
    m_certificate = whole;
    return std::nullopt;
}

std::optional<std::string> DashCertTracker::Tick() {
    if (!m_waiting || ++m_ticks_waited < kDashCertTimeoutTicks) {
        return std::nullopt;
    }
    if (m_next_part > 0) {
        return Discard("part " + std::to_string(m_next_part) + " missing");
    }
    Reset();
    return std::string("dash: no answer to GET_CERT; certificate unknown");
}
