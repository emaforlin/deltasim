/**
 * @file dash_info.h
 * @brief What the exporter knows about the dash it talks to (#122).
 *
 * The dash answers GET_INFO, and announces itself at boot, with DEVICE_INFO:
 * firmware version, protocol version, skin schema, OTA slot. ParseDeviceInfo()
 * reads that payload; DashInfoTracker decides what the session prints and shows:
 * "dash: fw <version>, protocol <major>.<minor>, licence <state>" once per change, or
 * "dash: unknown (pre-1.0)" when nothing came back within ~2 s of the port
 * opening — a dash built before the protocol had a version.
 *
 * InstallWatch decides how update-fw ended, once the dash has rebooted (#125).
 *
 * DashInfoTracker counts time in session ticks (kSessionTickInterval, 16 ms), like
 * the session's other timeouts; InstallWatch is given the time. Platform-free; tested in tests/exporter/test_dash_info.cpp.
 */

#ifndef DASH_INFO_H
#define DASH_INFO_H

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

#include "telemetry_protocol.h"

/* ~2 s of 16 ms session ticks without DEVICE_INFO: the dash is pre-1.0. */
constexpr int kDashInfoTimeoutTicks = 125;

constexpr const char* kDashUnknownText = "dash: unknown (pre-1.0)";

struct DashDeviceInfo {
    uint8_t proto_major = 0;
    uint8_t proto_minor = 0;
    uint8_t skin_schema = 0;
    uint8_t layout = 0;
    uint8_t running_slot = 0;
    uint8_t flags = 0;  // TELEM_DEVINFO_FLAG_*
    std::string fw_version;
    uint8_t license_state = TELEM_LICENSE_UNKNOWN;    // TELEM_LICENSE_*
    std::array<uint8_t, TELEM_DEVINFO_MAC_LEN> mac{};  // factory MAC; zeros if not reported

    bool operator==(const DashDeviceInfo&) const = default;
};

/**
 * @brief Read a DEVICE_INFO payload. A longer one (a newer minor appended fields)
 *        is read up to what this build knows; one under TELEM_DEVINFO_MIN_PAYLOAD
 *        bytes is rejected. The licence state and the MAC are read only from a
 *        full 1.2 payload; from a shorter one they are unknown and zeros.
 */
std::optional<DashDeviceInfo> ParseDeviceInfo(const uint8_t* payload, size_t len);

/** @brief "valid", "missing", ... for a TELEM_LICENSE_* value, as the firmware names them
 *         (docs/architecture/device-certificate.md); "unknown" for 0 and any other value. */
const char* DashLicenseName(uint8_t license_state);

/** @brief "dash: fw <version>, protocol <major>.<minor>, licence <state>". */
std::string FormatDashInfo(const DashDeviceInfo& info);

/* From RESULT OK to a verdict: the dash reboots, judges the new image 10 s after
 * boot, and on a failure reboots once more into the old one. */
constexpr std::chrono::milliseconds kInstallVerdictTimeout{30000};
/* The dash announces itself at boot only, and a passed self-test sends nothing:
 * GET_INFO this often is what finds out. */
constexpr std::chrono::milliseconds kInstallAskEvery{5000};

/** @brief How an update ended, as the line to log. */
struct InstallReport {
    bool installed = false;
    std::string message;
};

/**
 * @brief From update-fw's RESULT OK to the new image's self-test verdict (#125).
 *
 * The new image boots PENDING_VERIFY and can still be rolled back, so a DEVICE_INFO
 * with that flag is not a verdict and the wait goes on. Without it the dash reports
 * "installed <version> on ota_<n>", or "rolled back to <version>" when the rollback
 * flag is set. After kInstallVerdictTimeout the report says what was missing.
 */
class InstallWatch {
 public:
    using Ms = std::chrono::milliseconds;

    /** @brief RESULT OK arrived at @p now: the dash is rebooting. */
    void Start(Ms now);
    void Stop() { m_active = false; }
    bool Active() const { return m_active; }

    /** @brief A DEVICE_INFO arrived. Returns the verdict, once, when it is one. */
    std::optional<InstallReport> OnDeviceInfo(const DashDeviceInfo& info);

    /** @brief Once per session tick. Returns a report, once, when the wait runs out. */
    std::optional<InstallReport> Tick(Ms now);

    /** @brief True when a GET_INFO is due; the next is then kInstallAskEvery later. */
    bool TakeAskDue(Ms now);

 private:
    bool m_active = false;
    Ms m_deadline{0};
    Ms m_next_ask{0};
    std::optional<std::string> m_pending_version;  // from the last PENDING_VERIFY DEVICE_INFO
};

class DashInfoTracker {
 public:
    /** @brief The port opened or reopened, and GET_INFO went out: wait for the answer again. */
    void OnPortOpened();

    /** @brief A DEVICE_INFO arrived. Returns the line to log when it is news: the first
     *         since the port opened, the first after "unknown", or different from the last. */
    std::optional<std::string> OnDeviceInfo(const DashDeviceInfo& info);

    /** @brief Once per session tick. Returns kDashUnknownText once, when the wait runs out. */
    std::optional<std::string> Tick();

    /** @brief The status text: "" before the port opened and while waiting, else the last line. */
    const std::string& Status() const { return m_status; }

    /** @brief The last DEVICE_INFO since the port opened; empty while none has come. */
    const std::optional<DashDeviceInfo>& Info() const { return m_last; }

 private:
    enum class State { kIdle, kWaiting, kKnown, kUnknown };

    State m_state = State::kIdle;
    int m_ticks_waited = 0;
    std::optional<DashDeviceInfo> m_last;
    std::string m_status;
};

#endif /* DASH_INFO_H */
