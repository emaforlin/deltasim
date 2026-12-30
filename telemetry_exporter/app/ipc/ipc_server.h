/**
 * @file ipc_server.h
 * @brief What --ipc does with each command, and what it reports (#230).
 *
 * The commands and events are docs/architecture/exporter-ipc.md. One thread calls
 * all of it, and it is the only one that writes. Platform-free: the session and the
 * devices are behind IpcBackend. Tested in tests/exporter/test_ipc_server.cpp.
 */

#ifndef IPC_SERVER_H
#define IPC_SERVER_H

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "app/config/config_file.h"
#include "app/update/firmware_updater.h"
#include "gui/log_buffer.h"
#include "gui/rate_meter.h"
#include "ipc_backend.h"
#include "ipc_protocol.h"

class IpcServer {
 public:
    struct Options {
        std::filesystem::path config_path;
        std::function<std::unique_ptr<FirmwareUpdater>()> make_updater;
        std::function<std::chrono::milliseconds()> clock;
        std::function<void(const std::string&)> write_line;  // without the '\n'
    };

    /** `log` is the buffer the session and the updater log into. All must outlive the server. */
    IpcServer(IpcBackend& backend, LogBuffer& log, Options options);

    /** @brief Say hello, then load the settings (warnings go to the log). */
    void Begin();
    /** @brief Run the complete lines in `bytes`. */
    void OnInput(std::string_view bytes);
    /** @brief Run the last line, then quit. May be called again. */
    void OnInputClosed();
    /** @brief Write what changed. @return false: time to exit. */
    bool Tick();

 private:
    /* What to do with the image of the download that runs. */
    enum class Download { kNone, kKeep, kInstall, kDropped };

    void Run(const IpcLineReader::Line& line);
    void Handle(const IpcCommand& command);
    void Start(const IpcCommand& command);
    void Stop(const IpcCommand& command);
    void Send(const IpcCommand& command);
    void SetSettings(const IpcCommand& command);
    void Capture(const IpcCommand& command);
    void CancelCapture(const IpcCommand& command);
    void CheckFirmware(const IpcCommand& command);
    void DownloadFirmware(const IpcCommand& command);
    void InstallFirmware(const IpcCommand& command);
    void Cancel(const IpcCommand& command);
    void Quit();

    void Write(const std::string& line) const { m_options.write_line(line); }
    /** Write `line` if it differs from `last`, the last one of its kind. */
    void WriteIfChanged(const std::string& line, std::string* last) const;
    void Reply(const IpcCommand& command) const { Write(ReplyLine(command)); }
    void Refuse(const IpcCommand& command, const char* code, const std::string& message) const;

    /** An install is queued or being sent: nothing may stop the session or reach the port. */
    bool Sending(const SessionStatus& status) const { return m_install_pending || status.updating_firmware; }
    /** Sending(), or a check or a download that has not been dealt with. */
    bool FirmwareBusy(const SessionStatus& status) const;
    FirmwareUpdaterSnapshot Snapshot() const;

    bool Save();
    /** Queue the result of a report not seen yet. */
    void ObserveReport(const SessionStatus& status);
    void QueueResult(FirmwareReport::Outcome outcome, const std::string& version, const std::string& message);
    /** The one call of IpcBackend::UpdateFirmware(). */
    void SendImage(const SessionStatus& status, std::vector<uint8_t> image, std::string label);
    /** Send the verified image, unless the dash can no longer take it. */
    void HandOver();
    /** Stop a download. @return false if there was none. */
    bool DropDownload();
    void ResolveDownload(const FirmwareUpdaterSnapshot& update);

    void PollCapture();
    void WriteFirmware(const SessionStatus& status, const FirmwareUpdaterSnapshot& update);
    void WriteTelemetry(const SessionStatus& status);

    IpcBackend& m_backend;
    LogBuffer& m_log;
    const Options m_options;

    IpcLineReader m_reader;
    SavedConfig m_config;
    bool m_quitting = false;
    std::optional<CaptureTarget> m_capture;

    std::unique_ptr<FirmwareUpdater> m_updater;  // one per check
    std::optional<VerifiedFirmware> m_verified;  // downloaded and not yet installed
    Download m_download = Download::kNone;
    std::string m_download_version;
    bool m_install_pending = false;  // from SendImage() until a report arrives
    uint32_t m_report_seen = 0;
    std::vector<std::string> m_results;  // lines to write at the next Tick()

    uint64_t m_log_seen = 0;
    std::string m_state_line;
    std::string m_firmware_line;
    std::string m_progress_line;

    RateMeter m_rate;
    uint64_t m_frames_written = 0;
    std::optional<std::chrono::milliseconds> m_telemetry_written;
};

#endif /* IPC_SERVER_H */
