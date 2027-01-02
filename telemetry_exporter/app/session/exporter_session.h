/**
 * @file exporter_session.h
 * @brief One run of the exporter: game → packets → serial / recording, plus
 *        the dash commands sent along the way.
 *
 * Everything main.cpp used to do between parsing flags and Ctrl-C, so the CLI
 * and the GUI (#56) share it. Not thread-safe: the owner calls every method
 * from one thread. The CLI does that from main(); SessionRunner does it from a
 * worker thread for the GUI.
 */

#ifndef EXPORTER_SESSION_H
#define EXPORTER_SESSION_H

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "app/console/console_commands.h"
#include "app/dash/dash_info.h"
#include "app/session/session_status.h"
#include "common/exporter_config.h"
#include "common/log_sink.h"
#include "common/normalized_telemetry.h"
#include "io/serial/dash_stream_reader.h"

class CarSkinSwitcher;
class DashFinder;
class FirmwareSender;
class IGameProvider;
class InputBindings;
class Recorder;
class Serial;
class SerialProbePorts;
class TelemetryPump;
class XferLink;
struct FoundDash;

/* One Tick() per this, matching the ~60 Hz the sims publish at. */
constexpr auto kSessionTickInterval = std::chrono::milliseconds(16);

class ExporterSession {
 public:
    explicit ExporterSession(LogSink log = ConsoleLogSink());
    ~ExporterSession();
    ExporterSession(const ExporterSession&) = delete;
    ExporterSession& operator=(const ExporterSession&) = delete;

    /**
     * @brief Pick the game, open the recording and the port, bind the keys.
     *
     * A game that isn't running yet is not an error: Tick() keeps polling.
     * A recording that won't open is logged and skipped. A port that won't
     * open fails the start; one that goes away later is reopened by Tick().
     * With kAutoPort there is no port to open yet: Tick() looks for the dash,
     * and a missing one does not fail the start.
     *
     * @return false if the session could not start; the reason is logged.
     */
    bool Start(const ExporterConfig& config);

    /** @brief Close everything Start() opened. Safe to call when stopped. */
    void Stop();

    bool Running() const { return m_telemetry != nullptr; }

    /** @brief Replace the screen bindings, while running or not. */
    void SetBindings(const ScreenBindings& bindings);

    /**
     * @brief Send one command to the dash, 3× with one seq, and record each copy.
     *
     * Call it between Tick()s, so a command frame never lands in the middle of
     * a telemetry frame on the wire. `source` says what triggered it
     * ("console", "key F9", ...) for the log line. While the port is lost the
     * command is only recorded, and the log says so. While a firmware update
     * runs it is dropped, and the log says so.
     */
    void Send(const PendingCommand& command, const std::string& source);

    /**
     * @brief update-fw <path> (#125): install the firmware image at `path` on the dash.
     *
     * A transfer, not a command, so not Send(). The file is read and checked first
     * (io/xfer/firmware_image.h): a bad one, or one for another partition layout than
     * the dash's DEVICE_INFO, is logged and no transfer starts. Without a DEVICE_INFO
     * yet it asks for one and does not start either.
     * Then Tick() drives a FirmwareSender instead of everything else: no telemetry,
     * nothing recorded (ENTER_UPDATE included: a replay must not put a dash in update
     * mode), and Send() and the bindings hold off, so nothing lands between the XFER
     * frames. Progress is logged every 10 %. After the dash's RESULT or a failure the
     * port is back at 115200 and telemetry resumes; a pulled cable is
     * SerialState::kLost, reopened as usual. After OK, Tick() waits up to 30 s for
     * the new image's self-test (InstallWatch) and logs "installed <version> on
     * ota_<n>", or "rolled back to <version>".
     *
     * @return false if the update did not start; the reason is logged.
     */
    bool UpdateFirmware(const std::string& path);

    /** @brief update-fw with an image already in memory (the GUI's verified download, #128). `label` names it in the log. */
    bool UpdateFirmwareImage(std::vector<uint8_t> image, const std::string& label);

    bool UpdatingFirmware() const { return m_firmware != nullptr; }

    /** @brief End the transfer now (XFER_ABORT); nothing if none runs. */
    void CancelFirmwareUpdate();

    /**
     * @brief Retry a lost port when it is due (with kAutoPort, take one step of
     *        the search), read what the dash sent (its log
     *        lines and DEVICE_INFO), poll the key/button bindings (sending what
     *        they trigger), then run one telemetry cycle: poll → pack → send.
     *        While UpdateFirmware() runs, only the transfer moves.
     * @return true if the sim published a frame this tick.
     */
    bool Tick();

    SessionStatus Status() const;

 private:
    void Log(const std::string& message) const { m_log(LogLevel::kInfo, message); }
    void LogError(const std::string& message) const { m_log(LogLevel::kError, message); }

    std::unique_ptr<IGameProvider> SelectProvider(GameChoice game);
    /* update-fw's preconditions, then the transfer of an image in memory; each logs why not. */
    bool CanStartFirmwareUpdate();
    bool StartFirmwareTransfer(std::vector<uint8_t> image, const std::string& label);

    /** A failed write closes the Serial; notice that once and start retrying, or searching. */
    void CheckSerial();
    /** Reopen a lost port every kSerialReopenTicks ticks; with kAutoPort, one step of the search. */
    void RetrySerial();
    /** Port "auto" with no dash held: before the first find, and after a loss. */
    bool Searching() const;
    /** Take over the port the dash answered on, still open, and stream to it. */
    void AdoptDash(const FoundDash& found);
    /** A DEVICE_INFO, from PollDash() or the search: the status line and update-fw's verdict. */
    void TakeDeviceInfo(const DashDeviceInfo& info);
    /** The port just opened or reopened: ask the dash who it is (GET_INFO). */
    void AskDashInfo();
    /** Drain what the dash sent: log lines to the sink (LogLevel::kDash), DEVICE_INFO
     *  to m_dash_info. Never recorded. */
    void PollDash();
    /** One step of update-fw's transfer; ends it once the sender has a result. */
    void TickFirmwareUpdate();
    void EndFirmwareUpdate();
    /** After RESULT OK: ask the rebooted dash until its self-test has a verdict or 30 s pass. */
    void WatchInstall();
    void ReportInstall(const InstallReport& report);
    void Report(FirmwareReport::Outcome outcome, const std::string& message, bool may_be_installed = false);
    /** Log why update-fw did not start and report kNotStarted. Always false. */
    bool RefuseFirmwareUpdate(const std::string& reason);

    LogSink m_log;
    ScreenBindings m_bindings;

    std::unique_ptr<IGameProvider> m_game;
    std::unique_ptr<Recorder> m_recorder;
    std::unique_ptr<Serial> m_serial;
    /* Port "auto" (#229); both null with any other port. */
    std::unique_ptr<SerialProbePorts> m_probe_ports;
    std::unique_ptr<DashFinder> m_finder;
    std::unique_ptr<TelemetryPump> m_telemetry;
    std::unique_ptr<InputBindings> m_input;
    std::string m_port;
    std::unique_ptr<CarSkinSwitcher> m_car_skins;  // built by Start(); mapping edits apply at the next one

    uint8_t m_command_seq = 0;
    int m_consecutive_failures = 0;
    bool m_reported_disconnect = false;
    uint64_t m_frames = 0;
    bool m_serial_lost = false;
    int m_ticks_until_reopen = 0;

    DashStreamReader m_dash_reader;
    DashInfoTracker m_dash_info;

    /* update-fw (#125). The link wraps m_serial, so both go before it does. */
    std::unique_ptr<XferLink> m_xfer_link;
    std::unique_ptr<FirmwareSender> m_firmware;  // while a transfer runs
    int m_firmware_progress_step = 0;            // tenths of the image logged so far
    InstallWatch m_install;                      // after RESULT OK, until the self-test's verdict
    FirmwareReport m_firmware_report;            // the last update's; Stop() keeps it
};

#endif /* EXPORTER_SESSION_H */
