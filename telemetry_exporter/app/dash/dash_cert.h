/**
 * @file dash_cert.h
 * @brief Asks the dash for its device certificate and joins the answer (#181).
 *
 * The session sends GET_CERT after a DEVICE_INFO that is news, to a dash at protocol 1.2
 * or later. The dash answers with DEVICE_CERT frames (part, parts, data), part 0 first.
 * DashCertTracker accepts the parts in order and only when they add up to exactly
 * TELEM_XFER_CERT_SIZE bytes; anything else is discarded whole with one line to log, and
 * the wait ends. No retry: the next question goes out with the next DEVICE_INFO that is news.
 *
 * The certificate's bytes are never logged, recorded or saved: the lines carry counts only.
 *
 * Counts time in session ticks (16 ms), like DashInfoTracker. Platform-free; tested in
 * tests/exporter/test_dash_info.cpp.
 */

#ifndef DASH_CERT_H
#define DASH_CERT_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "dash_info.h"
#include "telemetry_protocol.h"

/* ~2 s of 16 ms session ticks without the whole answer. */
constexpr int kDashCertTimeoutTicks = 125;

using DashCertificate = std::array<uint8_t, TELEM_XFER_CERT_SIZE>;

class DashCertTracker {
 public:
    /** @brief The port opened: forget the certificate and any answer awaited. */
    void Reset() { *this = DashCertTracker{}; }

    /** @brief A DEVICE_INFO that is news arrived. Forgets the last certificate. Returns true
     *         when GET_CERT must go out now (protocol 1.2 or later); the wait starts here. */
    bool OnDashAnnounced(const DashDeviceInfo& info);

    /** @brief A DEVICE_CERT payload arrived. Returns the line to log when it spoils the answer.
     *         Ignored while no answer is awaited. */
    std::optional<std::string> OnDeviceCert(const uint8_t* payload, size_t len);

    /** @brief Once per session tick. Returns the line to log, once, when the wait runs out. */
    std::optional<std::string> Tick();

    /** @brief The whole certificate, or empty. Never log it. */
    const std::optional<DashCertificate>& Certificate() const { return m_certificate; }

 private:
    std::string Discard(const std::string& reason);  // Reset(), then the line

    bool m_waiting = false;
    int m_ticks_waited = 0;
    uint8_t m_parts = 0;
    uint8_t m_next_part = 0;       // parts received so far
    std::vector<uint8_t> m_bytes;  // their data
    std::optional<DashCertificate> m_certificate;
};

#endif /* DASH_CERT_H */
