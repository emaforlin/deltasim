/**
 * @file dash_info.h
 * @brief What the exporter knows about the dash it talks to (#122).
 *
 * The dash answers GET_INFO, and announces itself at boot, with DEVICE_INFO:
 * firmware version, protocol version, skin schema, OTA slot. ParseDeviceInfo()
 * reads that payload; DashInfoTracker decides what the session prints and shows:
 * "dash: fw <version>, protocol <major>.<minor>" once per change, or
 * "dash: unknown (pre-1.0)" when nothing came back within ~2 s of the port
 * opening — a dash built before the protocol had a version.
 *
 * Time is counted in session ticks (kSessionTickInterval, 16 ms), like the
 * session's other timeouts. Platform-free; tested in tests/exporter/test_dash_info.cpp.
 */

#ifndef DASH_INFO_H
#define DASH_INFO_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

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

    bool operator==(const DashDeviceInfo&) const = default;
};

/**
 * @brief Read a DEVICE_INFO payload. A longer one (a newer minor appended fields)
 *        is read up to what this build knows; a shorter one is rejected.
 */
std::optional<DashDeviceInfo> ParseDeviceInfo(const uint8_t* payload, size_t len);

/** @brief "dash: fw <version>, protocol <major>.<minor>". */
std::string FormatDashInfo(const DashDeviceInfo& info);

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

 private:
    enum class State { kIdle, kWaiting, kKnown, kUnknown };

    State m_state = State::kIdle;
    int m_ticks_waited = 0;
    std::optional<DashDeviceInfo> m_last;
    std::string m_status;
};

#endif /* DASH_INFO_H */
