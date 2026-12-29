#include "ipc_server.h"

#include <utility>
#include <variant>

#include "app/config/config_patch.h"
#include "app/input/capture_detector.h"
#include "io/xfer/firmware_image.h"

namespace {

using State = FirmwareUpdaterSnapshot::State;
using Outcome = FirmwareReport::Outcome;

constexpr std::chrono::milliseconds kTelemetryEvery{100};

constexpr const char* kBusyMessage = "a firmware update or check is running";

std::string PathToUtf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

bool SameBindings(const ScreenBindings& a, const ScreenBindings& b) {
    return a.key_next == b.key_next && a.key_prev == b.key_prev && a.button_next == b.button_next &&
           a.button_prev == b.button_prev && a.joystick == b.joystick;
}

/* As the GUI passes it: nothing for a dash that never answered. */
FirmwareDecision Decide(const SessionStatus& status, const std::optional<FirmwareManifest>& manifest) {
    const std::optional<DashDeviceInfo> dash = status.dash == kDashUnknownText ? std::nullopt : status.dash_info;
    return DecideFirmwareAction(dash, kExporterProtocol, manifest);
}

/* A dash is connected and has answered, or has had the time to. */
bool DashAnswered(const SessionStatus& status) {
    return status.running && status.serial == SerialState::kOpen && !status.dash.empty();
}

const char* ActionName(FirmwareAction action) {
    switch (action) {
        case FirmwareAction::kOfferUpdate:
            return "update";
        case FirmwareAction::kNeedsNewerExporter:
            return "needs_newer_exporter";
        case FirmwareAction::kCableUpdateNeeded:
            return "cable";
        case FirmwareAction::kUnknownDash:
            return "unknown_dash";
        case FirmwareAction::kNone:
        default:
            return "none";
    }
}

}  // namespace

IpcServer::IpcServer(IpcBackend& backend, LogBuffer& log, Options options)
    : m_backend(backend), m_log(log), m_options(std::move(options)) {}

void IpcServer::Begin() {
    Write(HelloLine());
    ConfigLoad load = LoadConfigFile(m_options.config_path);
    m_config = std::move(load.config);
    m_log.Add(LogLevel::kInfo, "Settings: " + PathToUtf8(m_options.config_path));
    for (const std::string& warning : load.warnings) {
        m_log.Add(LogLevel::kError, "Settings: " + warning);
    }
}

void IpcServer::OnInput(std::string_view bytes) {
    for (const IpcLineReader::Line& line : m_reader.Feed(bytes)) {
        Run(line);
    }
}

void IpcServer::OnInputClosed() {
    if (const auto line = m_reader.Finish()) {
        Run(*line);
    }
    Quit();
}

void IpcServer::Run(const IpcLineReader::Line& line) {
    if (line.too_long) {
        Write(ErrorLine({"", std::nullopt, "line_too_long",
                         "a line is at most " + std::to_string(kIpcMaxLine) + " bytes"}));
        return;
    }
    const std::variant<IpcCommand, IpcError> parsed = ParseIpcCommand(line.text);
    if (const IpcError* error = std::get_if<IpcError>(&parsed)) {
        Write(ErrorLine(*error));
        return;
    }
    Handle(std::get<IpcCommand>(parsed));
}

void IpcServer::Refuse(const IpcCommand& command, const char* code, const std::string& message) const {
    Write(ErrorLine({command.name, command.id, code, message}));
}

void IpcServer::Handle(const IpcCommand& command) {
    using Kind = IpcCommand::Kind;
    if (m_quitting && command.kind != Kind::kCancel) {
        Refuse(command, "quitting", "the exporter is quitting");
        return;
    }
    switch (command.kind) {
        case Kind::kStart:
            Start(command);
            break;
        case Kind::kStop:
            Stop(command);
            break;
        case Kind::kSend:
            Send(command);
            break;
        case Kind::kGetSettings:
            Write(SettingsReplyLine(command, m_config));
            break;
        case Kind::kSetSettings:
            SetSettings(command);
            break;
        case Kind::kListPorts:
            Write(PortsReplyLine(command, m_backend.SerialPorts()));
            break;
        case Kind::kListJoysticks:
            Write(JoysticksReplyLine(command, m_backend.Joysticks()));
            break;
        case Kind::kCapture:
            Capture(command);
            break;
        case Kind::kCancelCapture:
            CancelCapture(command);
            break;
        case Kind::kCheckFirmware:
            CheckFirmware(command);
            break;
        case Kind::kDownloadFirmware:
            DownloadFirmware(command);
            break;
        case Kind::kInstallFirmware:
            InstallFirmware(command);
            break;
        case Kind::kCancel:
            Cancel(command);
            break;
        case Kind::kQuit:
            Reply(command);
            Quit();
            break;
    }
}

void IpcServer::Start(const IpcCommand& command) {
    if (Sending(m_backend.Status())) {
        Refuse(command, "busy", kBusyMessage);
        return;
    }
    ExporterConfig config = m_config.exporter;
    if (!m_config.record_enabled) {
        config.record_path.clear();
    } else if (config.record_path.empty()) {
        Refuse(command, "bad_settings", "recording is on and there is no file to record to");
        return;
    }

    /* The session logs why it could not start: the last of those is the message. */
    const uint64_t before = m_log.LastSeq();
    m_rate.Reset();
    m_frames_written = 0;
    if (m_backend.Start(config)) {
        Reply(command);
        return;
    }
    std::string why = "Could not start; see the log.";
    for (const LogLine& line : m_log.Since(before)) {
        if (line.level == LogLevel::kError) why = line.text;
    }
    Refuse(command, "start_failed", why);
}

void IpcServer::Stop(const IpcCommand& command) {
    if (Sending(m_backend.Status())) {
        Refuse(command, "busy", kBusyMessage);
        return;
    }
    m_backend.Stop();
    m_rate.Reset();
    Reply(command);
}

void IpcServer::Send(const IpcCommand& command) {
    ConsoleLine line = ParseConsoleLine(command.line);
    const bool update = line.kind == ConsoleLineKind::kUpdateFirmware;
    if (!update && line.kind != ConsoleLineKind::kCommand) {
        const std::string why = line.kind == ConsoleLineKind::kError  ? line.error
                                : line.kind == ConsoleLineKind::kHelp ? "help is not a command for the dash"
                                                                      : "the line is empty";
        Refuse(command, "bad_line", why);
        return;
    }

    const SessionStatus status = m_backend.Status();
    if (!status.running) {
        Refuse(command, "not_running", "the exporter is not running");
        return;
    }
    /* A download that ends in an install is one too: a second image would replace
     * the queued one, and only one of them would get a result. */
    if (Sending(status) || (update && (status.awaiting_install_verdict || m_download == Download::kInstall))) {
        Refuse(command, "busy", kBusyMessage);
        return;
    }

    if (update) {
        std::vector<uint8_t> image;
        std::string error;
        if (!ReadFirmwareFile(line.path, &image, &error)) {
            Refuse(command, "no_file", error);
            return;
        }
        Reply(command);
        SendImage(status, std::move(image), line.path);
        return;
    }

    const bool sets_skin = line.command.cmd == SYS_CMD_SET_SKIN;
    const std::string skin(line.command.args.begin(), line.command.args.end());
    m_backend.Send(std::move(line.command));
    Reply(command);

    const std::vector<std::string> before = m_config.recent_skins;
    if (sets_skin && AddRecentSkin(m_config, skin) && m_config.recent_skins != before) {
        if (!Save()) {
            m_log.Add(LogLevel::kError, "Could not save the settings to " + PathToUtf8(m_options.config_path));
        }
        Write(SettingsLine(m_config));
    }
}

bool IpcServer::Save() { return SaveConfigFile(m_options.config_path, m_config); }

void IpcServer::SetSettings(const IpcCommand& command) {
    ConfigPatch patch = PatchConfig(m_config, command.settings);
    if (!patch.error.empty()) {
        Refuse(command, "bad_settings", patch.error);
        return;
    }
    const bool rebind = !SameBindings(m_config.exporter.bindings, patch.config.exporter.bindings);
    m_config = std::move(patch.config);
    if (rebind) {
        m_backend.SetBindings(m_config.exporter.bindings);
    }
    if (!Save()) {
        Refuse(command, "save_failed", "could not save the settings to " + PathToUtf8(m_options.config_path));
        return;
    }
    Write(SettingsReplyLine(command, m_config));
}

void IpcServer::Capture(const IpcCommand& command) {
    Reply(command);
    if (m_capture) {
        Write(CapturedLine(*m_capture, {}));
    }
    m_capture = command.target;
    m_backend.StartCapture(command.target);
}

void IpcServer::CancelCapture(const IpcCommand& command) {
    Reply(command);
    if (m_capture) {
        m_backend.CancelCapture();
        Write(CapturedLine(*m_capture, {}));
        m_capture.reset();
    }
}

void IpcServer::PollCapture() {
    if (!m_capture) {
        return;
    }
    IpcCapture capture;
    if (*m_capture == CaptureTarget::kKey) {
        const std::optional<int> key = m_backend.PollKey();
        if (!key) return;
        if (*key != kCaptureCancelled) capture = *key;
    } else {
        const std::optional<CapturedButton> button = m_backend.PollButton();
        if (!button) return;
        capture = *button;
    }
    Write(CapturedLine(*m_capture, capture));
    m_capture.reset();
}

FirmwareUpdaterSnapshot IpcServer::Snapshot() const {
    return m_updater ? m_updater->Snapshot() : FirmwareUpdaterSnapshot{};
}

bool IpcServer::FirmwareBusy(const SessionStatus& status) const {
    return Sending(status) || m_download != Download::kNone || Snapshot().state != State::kIdle;
}

void IpcServer::CheckFirmware(const IpcCommand& command) {
    if (!m_config.check_updates) {
        Refuse(command, "updates_off", "\"check_updates\" is false in the settings");
        return;
    }
    if (FirmwareBusy(m_backend.Status())) {
        Refuse(command, "busy", kBusyMessage);
        return;
    }
    /* StartCheck() works once per object. */
    m_updater = m_options.make_updater();
    m_verified.reset();
    m_updater->StartCheck();
    Reply(command);
}

void IpcServer::DownloadFirmware(const IpcCommand& command) {
    if (FirmwareBusy(m_backend.Status())) {
        Refuse(command, "busy", kBusyMessage);
        return;
    }
    const std::optional<FirmwareManifest> manifest = Snapshot().manifest;
    if (!manifest || !m_updater->StartDownload()) {
        Refuse(command, "no_update", "no published firmware is known; send check_firmware first");
        return;
    }
    m_verified.reset();
    m_download = Download::kKeep;
    m_download_version = manifest->version;
    Reply(command);
}

void IpcServer::InstallFirmware(const IpcCommand& command) {
    const SessionStatus status = m_backend.Status();
    if (!status.running || status.serial != SerialState::kOpen) {
        Refuse(command, "not_running", "the dash's port is not open");
        return;
    }
    if (FirmwareBusy(status) || status.awaiting_install_verdict) {
        Refuse(command, "busy", kBusyMessage);
        return;
    }
    if (status.telemetry_live) {
        Refuse(command, "telemetry_live", "telemetry is live; stop driving first");
        return;
    }
    const std::optional<FirmwareManifest> manifest = Snapshot().manifest;
    if (!manifest) {
        Refuse(command, "no_update", "no published firmware is known; send check_firmware first");
        return;
    }
    if (status.dash.empty()) {
        Refuse(command, "no_update", "the dash has not answered yet");
        return;
    }
    const FirmwareDecision decision = Decide(status, manifest);
    if (decision.action != FirmwareAction::kOfferUpdate) {
        Refuse(command, "no_update", decision.reason);
        return;
    }

    if (m_verified) {
        Reply(command);
        HandOver();
        return;
    }
    if (!m_updater->StartDownload()) {
        Refuse(command, "busy", kBusyMessage);
        return;
    }
    m_download = Download::kInstall;
    m_download_version = manifest->version;
    Reply(command);
}

void IpcServer::Cancel(const IpcCommand& command) {
    if (Sending(m_backend.Status())) {
        m_backend.CancelFirmwareUpdate();
    } else if (!DropDownload()) {
        Refuse(command, "nothing_to_cancel", "no download or update is running");
        return;
    }
    Reply(command);
}

bool IpcServer::DropDownload() {
    if (m_download != Download::kKeep && m_download != Download::kInstall) {
        return false;
    }
    m_updater->CancelDownload();
    if (m_download == Download::kInstall) {
        QueueResult(Outcome::kCancelled, m_download_version, "the download was cancelled");
    }
    m_download = Download::kDropped;
    return true;
}

void IpcServer::Quit() {
    if (m_quitting) {
        return;
    }
    m_quitting = true;
    DropDownload();
}

void IpcServer::QueueResult(Outcome outcome, const std::string& version, const std::string& message) {
    FirmwareReport report;
    report.outcome = outcome;
    report.version = version;
    report.message = message;
    m_results.push_back(ResultLine(report));
}

void IpcServer::ObserveReport(const SessionStatus& status) {
    const FirmwareReport& report = status.firmware_report;
    if (report.number == 0 || report.number == m_report_seen) {
        return;
    }
    m_report_seen = report.number;
    m_results.push_back(ResultLine(report));
    m_install_pending = false;
}

void IpcServer::SendImage(const SessionStatus& status, std::vector<uint8_t> image, std::string label) {
    /* A verdict that landed since the last Tick() would otherwise end this install. */
    ObserveReport(status);
    m_install_pending = true;
    m_backend.UpdateFirmware(std::move(image), std::move(label));
}

void IpcServer::HandOver() {
    VerifiedFirmware firmware = std::move(*m_verified);
    m_verified.reset();

    /* Again, since the download took its time: a restart may have found another dash. */
    const SessionStatus status = m_backend.Status();
    std::string why;
    if (!status.running || status.serial != SerialState::kOpen) {
        why = "the dash's port is not open";
    } else if (status.telemetry_live) {
        why = "telemetry is live; stop driving and try again";
    } else if (status.dash.empty()) {
        why = "the dash has not answered yet";
    } else if (const FirmwareDecision decision = Decide(status, Snapshot().manifest);
               decision.action != FirmwareAction::kOfferUpdate) {
        why = decision.reason.empty() ? "no update is offered for this dash" : decision.reason;
    }
    if (!why.empty()) {
        const char* stop = why.ends_with('.') ? "" : ".";
        m_log.Add(LogLevel::kError, "Firmware " + firmware.version + ": not installed: " + why + stop);
        QueueResult(Outcome::kNotStarted, firmware.version, why);
        return;
    }
    SendImage(status, std::move(firmware.image), "firmware " + firmware.version);
}

void IpcServer::ResolveDownload(const FirmwareUpdaterSnapshot& update) {
    if (m_download == Download::kNone || update.state != State::kIdle) {
        return;
    }
    std::optional<VerifiedFirmware> firmware = m_updater->TakeVerified();
    const Download download = std::exchange(m_download, Download::kNone);
    if (download == Download::kDropped) {
        return;
    }
    m_verified = std::move(firmware);
    if (download != Download::kInstall) {
        return;
    }
    if (m_verified) {
        HandOver();
    } else {
        QueueResult(Outcome::kNotStarted, m_download_version, update.error);
    }
}

bool IpcServer::Tick() {
    /* Copies first, so that the log lines explaining a change go out before it. */
    const SessionStatus status = m_backend.Status();
    const FirmwareUpdaterSnapshot update = Snapshot();

    PollCapture();
    /* Before the download: HandOver() reads a newer status, and this copy must not
     * be observed after that one. */
    ObserveReport(status);
    ResolveDownload(update);

    for (const LogLine& line : m_log.Since(m_log_seen)) {
        Write(LogEventLine(line));
        m_log_seen = line.seq;
    }

    WriteIfChanged(StateLine(status), &m_state_line);
    WriteFirmware(status, update);
    if (status.updating_firmware && status.firmware_total > 0) {
        WriteIfChanged(ProgressLine(status.firmware_acked, status.firmware_total), &m_progress_line);
    } else {
        m_progress_line.clear();
    }
    for (const std::string& result : m_results) {
        Write(result);
    }
    m_results.clear();
    WriteTelemetry(status);

    /* A command that was answered with a reply must reach the session before it stops. */
    return !m_quitting || Sending(status) || m_backend.CommandsQueued();
}

void IpcServer::WriteIfChanged(const std::string& line, std::string* last) const {
    if (line != *last) {
        Write(line);
        *last = line;
    }
}

void IpcServer::WriteFirmware(const SessionStatus& status, const FirmwareUpdaterSnapshot& update) {
    const char* phase = status.awaiting_install_verdict    ? "testing"
                        : Sending(status)                  ? "sending"
                        : update.state == State::kDownloading ? "downloading"
                        : m_verified                       ? "downloaded"
                        : update.state == State::kChecking ? "checking"
                        : update.checked                   ? "checked"
                                                           : "unchecked";
    std::optional<IpcFirmwareOffer> offer;
    if (update.manifest) {
        offer = IpcFirmwareOffer{update.manifest->version, "no_dash", ""};
        if (DashAnswered(status)) {
            const FirmwareDecision decision = Decide(status, update.manifest);
            offer->action = ActionName(decision.action);
            offer->message = decision.reason;
        }
    }
    WriteIfChanged(FirmwareLine(phase, offer, update.error), &m_firmware_line);
}

void IpcServer::WriteTelemetry(const SessionStatus& status) {
    if (!status.running) {
        return;
    }
    const std::chrono::milliseconds now = m_options.clock();
    m_rate.Sample(std::chrono::duration<double>(now).count(), status.frames);
    if (status.frames == 0 || status.frames == m_frames_written ||
        (m_telemetry_written && now - *m_telemetry_written < kTelemetryEvery)) {
        return;
    }
    Write(TelemetryLine(status.latest, m_rate.Rate()));
    m_frames_written = status.frames;
    m_telemetry_written = now;
}
