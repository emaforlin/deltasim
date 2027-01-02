/**
 * @file session_status.h
 * @brief What an ExporterSession reports about itself, as plain data.
 *
 * Apart from exporter_session.h so that portable code (app/ipc/) can read it.
 */

#ifndef SESSION_STATUS_H
#define SESSION_STATUS_H

#include <cstdint>
#include <optional>
#include <string>

#include "app/dash/dash_info.h"
#include "common/normalized_telemetry.h"

enum class SerialState {
    kOff,   // no port configured
    kOpen,  // streaming to it
    kLost,  // it went away mid-session (unplugged, dash rebooted); reopened about once a second
    kSearching,  // port "auto": no dash found yet, or it was lost; looking for it
};

/** How the last firmware update went. A counter rather than a queue: readers compare `number`. */
struct FirmwareReport {
    enum class Outcome { kNone, kNotStarted, kFailed, kCancelled, kAccepted, kInstalled, kNotInstalled };
    uint32_t number = 0;  // +1 for each report of this ExporterSession, across Start()/Stop(); 0: none yet
    Outcome outcome = Outcome::kNone;
    std::string version;            // the image's; empty when it was never read
    std::string message;            // one line, without the "update-fw: " prefix
    bool may_be_installed = false;  // FirmwareUpdateResult::may_be_installed
};

/** What a status bar shows. A copy, so it can cross threads. */
struct SessionStatus {
    bool running = false;
    std::string game;             // provider name; empty while stopped
    bool telemetry_live = false;  // frames arriving; false until the first, and after ~1 s without one
    uint64_t frames = 0;          // frames read from the sim since Start()
    SerialState serial = SerialState::kOff;
    std::string port;  // device path while open, e.g. \\.\COM3; empty while searching
    bool recording = false;
    /* "dash: fw <version>, protocol <major>.<minor>" or kDashUnknownText; empty
     * without a port, while searching and while the answer to GET_INFO is awaited (#122). */
    std::string dash;
    std::optional<DashDeviceInfo> dash_info;  // DashInfoTracker::Info(): the last DEVICE_INFO since the port opened
    bool updating_firmware = false;           // a transfer runs (UpdatingFirmware())
    uint32_t firmware_acked = 0;              // FirmwareSender::progress() while it runs
    uint32_t firmware_total = 0;
    bool awaiting_install_verdict = false;  // InstallWatch active: RESULT OK, self-test pending
    FirmwareReport firmware_report;
    NormalizedTelemetry latest{};
};

#endif /* SESSION_STATUS_H */
