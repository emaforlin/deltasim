#include "gui_app.h"

#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "file_dialog.h"
#include "imgui.h"
#include "imgui_stdlib.h"
#include "app/input/input_names.h"
#include "app/platform/http_client_win.h"
#include "app/update/firmware_manifest.h"
#include "app/update/release_key.h"
#include "app/update/update_args.h"

namespace {

constexpr ImVec4 kGreen{0.35f, 0.85f, 0.45f, 1.0f};
constexpr ImVec4 kYellow{0.95f, 0.80f, 0.25f, 1.0f};
constexpr ImVec4 kOrange{1.0f, 0.55f, 0.20f, 1.0f};
constexpr ImVec4 kGrey{0.55f, 0.55f, 0.55f, 1.0f};
constexpr ImVec4 kRed{0.95f, 0.30f, 0.30f, 1.0f};

constexpr const char* kNoPortLabel = "None (record only)";

struct GameItem {
    GameChoice game;
    const char* label;
};
constexpr GameItem kGames[] = {
    {GameChoice::kAuto, "Auto-detect"},
    {GameChoice::kAcc, "Assetto Corsa Competizione"},
    {GameChoice::kIRacing, "iRacing"},
};

/* "\\.\COM3" → "COM3": the session reports the device path it opened. */
std::string DisplayPort(const std::string& port) {
    return port.rfind("\\\\.\\", 0) == 0 ? port.substr(4) : port;
}

/* A coloured dot and a label, for the status bar. */
void StatusItem(const ImVec4& color, const std::string& text) {
    const float line = ImGui::GetTextLineHeight();
    const float radius = line * 0.3f;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(at.x + radius, at.y + line * 0.5f), radius,
                                                ImGui::GetColorU32(color));
    ImGui::Dummy(ImVec2(radius * 2.0f, line));
    ImGui::SameLine();
    ImGui::TextUnformatted(text.c_str());
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemSpacing.x * 4.0f);
}

/* Paths can hold any character the user name does; ImGui and the log want UTF-8. */
std::string PathToUtf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::string Stamp(std::chrono::system_clock::time_point time) {
    const std::time_t t = std::chrono::system_clock::to_time_t(time);
    std::tm local{};
    localtime_s(&local, &t);
    char text[16];
    std::strftime(text, sizeof(text), "%H:%M:%S", &local);
    return text;
}


}  // namespace

GuiApp::GuiApp(const std::vector<std::string>& args) : m_config_path(DefaultConfigPath()), m_runner(m_log.Sink()) {
    ConfigLoad load = LoadConfigFile(m_config_path);
    m_config = std::move(load.config);
    m_log.Add(LogLevel::kInfo, "Settings: " + PathToUtf8(m_config_path));
    for (const std::string& warning : load.warnings) {
        m_log.Add(LogLevel::kError, "Settings: " + warning);
    }
    m_ports = ListComPorts();
    m_joysticks = ListJoysticks();
    if (!m_config.recent_skins.empty()) {
        m_skin = m_config.recent_skins.front();
    }

    const UpdateArgs update_args = ParseUpdateArgs(args);
    for (const std::string& warning : update_args.warnings) {
        m_log.Add(LogLevel::kError, warning);
    }
    if (!m_config.check_updates) {
        m_log.Add(LogLevel::kInfo, "Firmware check: off (\"check_updates\": false in exporter.json).");
    } else {
        const std::string base = update_args.base_url.value_or(kDefaultUpdateBaseUrl);
        m_updater = std::make_unique<FirmwareUpdater>(MakeWinHttpClient(), base, kReleaseKeyPem, m_log.Sink());
        if (update_args.base_url) {
            m_log.Add(LogLevel::kInfo, "Firmware check: using " + base + " (--update-url).");
        }
        m_updater->StartCheck();
    }

    if (m_config.autostart_streaming) {
        StartStreaming();
    }
}

void GuiApp::StartStreaming() {
    ExporterConfig config = m_config.exporter;
    if (!m_config.record_enabled) {
        config.record_path.clear();
    } else if (config.record_path.empty()) {
        m_start_error = "Choose a file to record to, or untick Record.";
        return;
    }

    // The session logs why it could not start; show the last of those next to the button.
    const uint64_t before = m_log.LastSeq();
    m_rate.Reset();
    if (m_runner.Start(config)) {
        m_start_error.clear();
        return;
    }
    m_start_error = "Could not start; see the log.";
    for (const LogLine& line : m_log.Since(before)) {
        if (line.level == LogLevel::kError) m_start_error = line.text;
    }
}

void GuiApp::StopStreaming() {
    m_runner.Stop();
    m_rate.Reset();
}

void GuiApp::Save() {
    if (SaveConfigFile(m_config_path, m_config)) {
        m_save_failed_reported = false;
    } else if (!m_save_failed_reported) {
        m_log.Add(LogLevel::kError, "Could not save the settings to " + PathToUtf8(m_config_path));
        m_save_failed_reported = true;  // once, not on every change
    }
}

void GuiApp::Shutdown(const WindowPlacement& window) {
    m_runner.Stop();
    m_config.window = window;
    Save();
}

void GuiApp::Draw() {
    PullLog();
    PollCapture();
    m_status = m_runner.Status();
    TakeVerifiedFirmware();
    if (m_status.running) {
        m_rate.Sample(ImGui::GetTime(), m_status.frames);
    }
    m_label_width = ImGui::CalcTextSize("Next button").x + ImGui::GetStyle().ItemSpacing.x * 2.0f;

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::Begin("main", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);

    DrawStatusBar();
    ImGui::Separator();

    // The panels get what the log leaves: it keeps at least ~6 lines, or 30 % of the window.
    const float log_height =
        std::max(ImGui::GetContentRegionAvail().y * 0.3f, ImGui::GetTextLineHeightWithSpacing() * 7.0f);
    ImGui::BeginChild("panels", ImVec2(0, std::max(ImGui::GetContentRegionAvail().y - log_height, 1.0f)));
    if (ImGui::BeginTable("layout", 2, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        DrawConnection();
        ImGui::Spacing();
        DrawBindings();
        ImGui::TableNextColumn();
        DrawCommands();
        ImGui::Spacing();
        DrawTelemetry();
        ImGui::EndTable();
    }
    ImGui::EndChild();

    DrawLog(ImGui::GetContentRegionAvail().y);

    ImGui::End();
}

void GuiApp::Row(const char* label) const {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine(m_label_width);
    ImGui::SetNextItemWidth(-FLT_MIN);
}

/* ── Status bar ────────────────────────────────────────────────────────────── */

void GuiApp::DrawStatusBar() {
    if (!m_status.running) {
        StatusItem(kGrey, "Stopped");
        ImGui::NewLine();
        return;
    }

    switch (m_status.serial) {
        case SerialState::kOff:
            StatusItem(kGrey, "No serial port");
            break;
        case SerialState::kOpen:
            StatusItem(kGreen, DisplayPort(m_status.port));
            break;
        case SerialState::kLost:
            StatusItem(kOrange, DisplayPort(m_status.port) + " lost, retrying");
            break;
        case SerialState::kSearching:
            StatusItem(kYellow, "Looking for the dash");
            break;
    }

    /* #122: what the dash answered to GET_INFO; empty while it is awaited. */
    if (m_status.serial == SerialState::kOpen && !m_status.dash.empty()) {
        StatusItem(m_status.dash == kDashUnknownText ? kYellow : kGreen, m_status.dash);
    }

    if (m_status.telemetry_live) {
        char rate[32];
        std::snprintf(rate, sizeof(rate), " %.0f fps", m_rate.Rate());
        StatusItem(kGreen, m_status.game + rate);
    } else {
        StatusItem(kYellow, "Waiting for " + m_status.game);
    }

    if (m_status.recording) {
        StatusItem(kRed, "Recording");
    }
    ImGui::NewLine();
}

/* ── Connection ────────────────────────────────────────────────────────────── */

std::string GuiApp::PortLabel(const std::string& port) const {
    if (port.empty()) {
        return kNoPortLabel;
    }
    if (port == kAutoPort) return "Automatic";
    for (const ComPortInfo& info : m_ports) {
        if (info.port == port) return info.description;
    }
    return port + " (not found)";
}

void GuiApp::DrawConnection() {
    ImGui::SeparatorText("Connection");
    const bool running = m_runner.Running();

    // What a session starts with can't change under it.
    ImGui::BeginDisabled(running);

    std::string& port = m_config.exporter.port;
    Row("Port");
    if (ImGui::BeginCombo("##port", PortLabel(port).c_str())) {
        if (ImGui::IsWindowAppearing()) {
            m_ports = ListComPorts();  // fresh each time the list opens: the dash may just have been plugged in
        }
        if (ImGui::Selectable(kNoPortLabel, port.empty())) {
            port.clear();
            Save();
        }
        for (const ComPortInfo& info : m_ports) {
            if (ImGui::Selectable(info.description.c_str(), info.port == port)) {
                port = info.port;
                Save();
            }
        }
        if (m_ports.empty()) {
            ImGui::TextDisabled("No serial ports found");
        }
        ImGui::EndCombo();
    }

    GameChoice& game = m_config.exporter.game;
    const char* game_label = kGames[0].label;
    for (const GameItem& item : kGames) {
        if (item.game == game) game_label = item.label;
    }
    Row("Game");
    if (ImGui::BeginCombo("##game", game_label)) {
        for (const GameItem& item : kGames) {
            if (ImGui::Selectable(item.label, item.game == game)) {
                game = item.game;
                Save();
            }
        }
        ImGui::EndCombo();
    }

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Record");
    ImGui::SameLine(m_label_width);
    if (ImGui::Checkbox("##record", &m_config.record_enabled)) {
        Save();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!m_config.record_enabled);
    const char* browse = "Browse...";
    const float browse_width = ImGui::CalcTextSize(browse).x + ImGui::GetStyle().FramePadding.x * 2.0f;
    ImGui::SetNextItemWidth(-(browse_width + ImGui::GetStyle().ItemSpacing.x));
    ImGui::InputTextWithHint("##record_path", "file.trec", &m_config.exporter.record_path);
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        Save();
    }
    ImGui::SameLine();
    if (ImGui::Button(browse)) {
        if (std::optional<std::string> path = AskRecordingPath(m_config.exporter.record_path)) {
            m_config.exporter.record_path = *path;
            Save();
        }
    }
    ImGui::EndDisabled();

    ImGui::EndDisabled();  // running

    if (ImGui::Checkbox("Start streaming when the app opens", &m_config.autostart_streaming)) {
        Save();
    }

    if (ImGui::Button(running ? "Stop" : "Start", ImVec2(-FLT_MIN, ImGui::GetFrameHeight() * 1.4f))) {
        running ? StopStreaming() : StartStreaming();
    }
    if (!running && !m_start_error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, kRed);
        ImGui::TextWrapped("%s", m_start_error.c_str());
        ImGui::PopStyleColor();
    }
}

/* ── Dash commands ─────────────────────────────────────────────────────────── */

namespace {

/* Width for each of `count` buttons sharing what is left of the line. */
float ShareWidth(int count) {
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    return (ImGui::GetContentRegionAvail().x - spacing * static_cast<float>(count - 1)) / static_cast<float>(count);
}

float ButtonWidth(const char* label) {
    return ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0f;
}

std::string Trimmed(const std::string& text) {
    const size_t first = text.find_first_not_of(" \t");
    if (first == std::string::npos) return {};
    return text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

}  // namespace

void GuiApp::ApplySkin() {
    const std::string name = Trimmed(m_skin);
    if (name.empty() || name.size() > kConsoleSkinNameMax) {
        return;
    }
    Send(MakeSetSkin(name));
    AddRecentSkin(m_config, name);
    Save();
    m_skin = name;
}

void GuiApp::TakeVerifiedFirmware() {
    if (!m_updater) {
        return;
    }
    std::optional<VerifiedFirmware> firmware = m_updater->TakeVerified();
    if (!firmware) {
        return;
    }
    const std::string not_installed = "Firmware " + firmware->version + ": not installed: ";
    if (!m_status.running || m_status.serial != SerialState::kOpen) {
        m_log.Add(LogLevel::kError, not_installed + "the dash's port is not open.");
    } else if (m_status.telemetry_live) {
        m_log.Add(LogLevel::kError, not_installed + "telemetry is live; stop driving and click again.");
    } else {
        m_runner.EnqueueFirmwareUpdate(std::move(firmware->image), "firmware " + firmware->version);
    }
}

void GuiApp::DrawFirmwareLine() {
    if (!m_updater) {
        return;
    }
    const FirmwareUpdaterSnapshot update = m_updater->Snapshot();
    const auto indeterminate = [](const std::string& label) {
        ImGui::ProgressBar(-1.0f * static_cast<float>(ImGui::GetTime()), ImVec2(-FLT_MIN, 0.0f), label.c_str());
        ImGui::Spacing();
    };

    if (m_status.updating_firmware) {
        const float fraction = m_status.firmware_total > 0 ? static_cast<float>(m_status.firmware_acked) /
                                                                 static_cast<float>(m_status.firmware_total)
                                                           : 0.0f;
        const std::string label = "Updating dash: " + std::to_string(static_cast<int>(fraction * 100.0f)) + "%";
        ImGui::ProgressBar(fraction, ImVec2(-FLT_MIN, 0.0f), label.c_str());
        ImGui::Spacing();
        return;
    }
    if (m_status.awaiting_install_verdict) {
        indeterminate("Waiting for the dash's self-test...");
        return;
    }
    if (update.state == FirmwareUpdaterSnapshot::State::kDownloading && update.manifest) {
        indeterminate("Downloading firmware " + update.manifest->version + "...");
        return;
    }
    /* m_status.dash is empty while GET_INFO's answer is awaited. */
    if (!m_status.running || m_status.serial != SerialState::kOpen || m_status.dash.empty()) {
        return;
    }

    const std::optional<DashDeviceInfo> dash =
        m_status.dash == kDashUnknownText ? std::nullopt : m_status.dash_info;
    const FirmwareDecision decision = DecideFirmwareAction(dash, kExporterProtocol, update.manifest);
    if (decision.reason.empty()) {
        return;
    }
    if (decision.action == FirmwareAction::kNone) {
        ImGui::TextDisabled("%s", decision.reason.c_str());
    } else {
        ImGui::PushStyleColor(ImGuiCol_Text, decision.action == FirmwareAction::kOfferUpdate ? kGreen : kYellow);
        ImGui::TextWrapped("%s", decision.reason.c_str());
        ImGui::PopStyleColor();
    }
    if (decision.action == FirmwareAction::kOfferUpdate) {
        ImGui::BeginDisabled(m_status.telemetry_live);
        const std::string button = "Update dash to " + decision.version;
        if (ImGui::Button(button.c_str(), ImVec2(-FLT_MIN, 0.0f))) {
            m_updater->StartDownload();
        }
        ImGui::EndDisabled();
        if (m_status.telemetry_live) {
            ImGui::TextWrapped("Telemetry pauses for about 30 s: stop driving to update.");
        }
        if (!update.error.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, kRed);
            ImGui::TextWrapped("%s", update.error.c_str());
            ImGui::PopStyleColor();
        }
    }
    ImGui::Spacing();
}

void GuiApp::DrawCommands() {
    ImGui::SeparatorText("Dash");
    DrawFirmwareLine();
    const bool running = m_runner.Running();
    if (!running) {
        ImGui::TextDisabled("Start streaming to send commands.");
    }
    ImGui::BeginDisabled(!running);
    const float spacing = ImGui::GetStyle().ItemSpacing.x;

    // Pages: the two big buttons are the ones used mid-session.
    const float tall = ImGui::GetFrameHeight() * 1.6f;
    if (ImGui::Button("< Prev", ImVec2(ShareWidth(2), tall))) Send(MakeCycleScreen(-1));
    ImGui::SameLine();
    if (ImGui::Button("Next >", ImVec2(-FLT_MIN, tall))) Send(MakeCycleScreen(+1));

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Page");
    ImGui::SameLine(m_label_width);
    ImGui::SetNextItemWidth(-(ButtonWidth("Go") + spacing));
    if (ImGui::InputInt("##page", &m_page_index)) {
        m_page_index = std::clamp(m_page_index, 0, 255);
    }
    ImGui::SameLine();
    if (ImGui::Button("Go")) Send(MakeSetScreen(static_cast<uint8_t>(m_page_index)));

    // Skin: typed, or picked from the ones used before. The dash can't list
    // its skins (there is no way back from it), so these are the only hints.
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Skin");
    ImGui::SameLine(m_label_width);
    const float arrow = ImGui::GetFrameHeight();
    ImGui::SetNextItemWidth(-(arrow + ButtonWidth("Apply") + spacing * 2.0f));
    if (ImGui::InputTextWithHint("##skin", "skin name", &m_skin, ImGuiInputTextFlags_EnterReturnsTrue)) {
        ApplySkin();
    }
    ImGui::SameLine(0.0f, spacing);
    if (ImGui::BeginCombo("##recent_skins", nullptr, ImGuiComboFlags_NoPreview | ImGuiComboFlags_PopupAlignLeft)) {
        if (m_config.recent_skins.empty()) {
            ImGui::TextDisabled("No skins used yet");
        }
        for (const std::string& name : m_config.recent_skins) {
            if (ImGui::Selectable(name.c_str(), name == m_skin)) m_skin = name;
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    const std::string skin = Trimmed(m_skin);
    const bool skin_ok = !skin.empty() && skin.size() <= kConsoleSkinNameMax;
    ImGui::BeginDisabled(!skin_ok);
    if (ImGui::Button("Apply")) ApplySkin();
    ImGui::EndDisabled();
    if (skin.size() > kConsoleSkinNameMax) {
        ImGui::SameLine(m_label_width);
        ImGui::PushStyleColor(ImGuiCol_Text, kRed);
        ImGui::Text("At most %zu bytes.", kConsoleSkinNameMax);
        ImGui::PopStyleColor();
    }
    ImGui::Dummy(ImVec2(m_label_width - spacing, 0.0f));
    ImGui::SameLine();
    if (ImGui::Button("Reload skin", ImVec2(-FLT_MIN, 0.0f))) Send(MakeReloadSkin());

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Backlight");
    ImGui::SameLine(m_label_width);
    if (ImGui::Button("On", ImVec2(ShareWidth(2), 0.0f))) Send(MakeSetBacklight(100));
    ImGui::SameLine();
    if (ImGui::Button("Off", ImVec2(-FLT_MIN, 0.0f))) Send(MakeSetBacklight(0));

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Overlay");
    ImGui::SetItemTooltip("The render debug overlay. Only firmware built with\nCONFIG_RENDER_ENGINE_DEBUG has one.");
    ImGui::SameLine(m_label_width);
    const float third = ShareWidth(3);
    if (ImGui::Button("Show", ImVec2(third, 0.0f))) Send(MakeDebugOverlay(OverlayMode::kShow));
    ImGui::SameLine();
    if (ImGui::Button("Hide", ImVec2(third, 0.0f))) Send(MakeDebugOverlay(OverlayMode::kHide));
    ImGui::SameLine();
    if (ImGui::Button("Toggle", ImVec2(-FLT_MIN, 0.0f))) Send(MakeDebugOverlay(OverlayMode::kToggle));

    ImGui::Spacing();
    if (ImGui::Button("Reboot dash...", ImVec2(-FLT_MIN, 0.0f))) m_ask_reboot = true;

    ImGui::EndDisabled();

    // Outside the disabled block, or the dialog's own buttons would be disabled too.
    if (m_ask_reboot) {
        ImGui::OpenPopup("Reboot the dash?");
        m_ask_reboot = false;
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Reboot the dash?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("The dash restarts and comes back with the skin it boots into.");
        const float width = ButtonWidth("Cancel") * 1.5f;
        if (ImGui::Button("Reboot", ImVec2(width, 0.0f))) {
            Send(MakeReboot());
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(width, 0.0f)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

/* ── Screen bindings ───────────────────────────────────────────────────────── */

void GuiApp::StartCapture(CaptureTarget target) {
    CancelCapture();  // one at a time
    m_capture = target;
    if (target == CaptureTarget::kKeyNext || target == CaptureTarget::kKeyPrev) {
        m_key_capture.Start();
    } else {
        m_joysticks = ListJoysticks();  // for the "no controller" hint
        m_button_capture.Start();
    }
    /* ImGui's own keyboard navigation would see the captured key too: Space or
     * Enter would press the focused "Change..." button again and restart the
     * capture. It is off until the capture ends. */
    ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
}

void GuiApp::CancelCapture() {
    m_key_capture.Cancel();
    m_button_capture.Cancel();
    m_capture = CaptureTarget::kNone;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
}

void GuiApp::PollCapture() {
    ScreenBindings& bindings = m_config.exporter.bindings;
    switch (m_capture) {
        case CaptureTarget::kNone:
            return;
        case CaptureTarget::kKeyNext:
        case CaptureTarget::kKeyPrev: {
            const std::optional<int> key = m_key_capture.Poll();
            if (!key) return;
            if (*key != kCaptureCancelled) {
                std::string& slot = (m_capture == CaptureTarget::kKeyNext) ? bindings.key_next : bindings.key_prev;
                slot = KeyName(*key).value_or("");
                BindingsChanged();
            }
            break;
        }
        case CaptureTarget::kButtonNext:
        case CaptureTarget::kButtonPrev: {
            const std::optional<CapturedButton> captured = m_button_capture.Poll();
            if (!captured) return;
            int& slot = (m_capture == CaptureTarget::kButtonNext) ? bindings.button_next : bindings.button_prev;
            slot = captured->button;
            bindings.joystick = captured->joystick;  // the device it was pressed on
            BindingsChanged();
            break;
        }
    }
    CancelCapture();  // done either way
}

void GuiApp::BindingsChanged() {
    if (m_runner.Running()) {
        m_runner.SetBindings(m_config.exporter.bindings);  // applied on the worker's next tick
    }
    Save();
}

std::string GuiApp::JoystickLabel(int joystick) const {
    if (joystick < 0) {
        return "First connected";
    }
    for (const JoystickInfo& info : m_joysticks) {
        if (info.id == joystick) return std::to_string(info.id) + ": " + info.name;
    }
    return "Joystick " + std::to_string(joystick) + " (not connected)";
}

void GuiApp::DrawBindingRow(const char* label, const std::string& value, CaptureTarget target) {
    ImGui::PushID(label);
    const bool capturing = (m_capture == target);
    const bool is_key = (target == CaptureTarget::kKeyNext || target == CaptureTarget::kKeyPrev);
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float change_width = ButtonWidth("Change...");
    const float clear_width = ButtonWidth("Clear");

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine(m_label_width);

    // The value, in a frame like the other fields, sized to leave room for the buttons.
    const float value_width = ImGui::GetContentRegionAvail().x - change_width - clear_width - spacing * 2.0f;
    std::string shown = value.empty() ? "None" : value;
    if (capturing) {
        shown = is_key ? "Press a key... (Esc cancels)" : "Press a button...";
        if (!is_key && m_joysticks.empty()) shown = "No controller connected";
    }
    ImGui::PushStyleColor(ImGuiCol_Text, capturing ? kYellow : ImGui::GetStyleColorVec4(ImGuiCol_Text));
    ImGui::BeginDisabled(value.empty() && !capturing);
    ImGui::Button(shown.c_str(), ImVec2(value_width, 0.0f));  // display only
    ImGui::EndDisabled();
    ImGui::PopStyleColor();

    ImGui::SameLine();
    if (capturing) {
        if (ImGui::Button("Cancel", ImVec2(change_width, 0.0f))) CancelCapture();
    } else if (ImGui::Button("Change...", ImVec2(change_width, 0.0f))) {
        StartCapture(target);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(value.empty() || capturing);
    if (ImGui::Button("Clear", ImVec2(clear_width, 0.0f))) {
        ScreenBindings& bindings = m_config.exporter.bindings;
        switch (target) {
            case CaptureTarget::kKeyNext: bindings.key_next.clear(); break;
            case CaptureTarget::kKeyPrev: bindings.key_prev.clear(); break;
            case CaptureTarget::kButtonNext: bindings.button_next = 0; break;
            case CaptureTarget::kButtonPrev: bindings.button_prev = 0; break;
            case CaptureTarget::kNone: break;
        }
        BindingsChanged();
    }
    ImGui::EndDisabled();
    ImGui::PopID();
}

void GuiApp::DrawBindings() {
    ImGui::SeparatorText("Screen bindings");
    ImGui::TextDisabled("Work while the sim has the focus.");
    const ScreenBindings& bindings = m_config.exporter.bindings;
    const auto button_text = [](int button) { return button ? "Button " + std::to_string(button) : std::string(); };

    DrawBindingRow("Next key", bindings.key_next, CaptureTarget::kKeyNext);
    DrawBindingRow("Prev key", bindings.key_prev, CaptureTarget::kKeyPrev);
    DrawBindingRow("Next button", button_text(bindings.button_next), CaptureTarget::kButtonNext);
    DrawBindingRow("Prev button", button_text(bindings.button_prev), CaptureTarget::kButtonPrev);

    Row("Controller");
    if (ImGui::BeginCombo("##joystick", JoystickLabel(bindings.joystick).c_str())) {
        if (ImGui::IsWindowAppearing()) {
            m_joysticks = ListJoysticks();
        }
        if (ImGui::Selectable("First connected", bindings.joystick < 0)) {
            m_config.exporter.bindings.joystick = -1;
            BindingsChanged();
        }
        for (const JoystickInfo& info : m_joysticks) {
            const std::string text = std::to_string(info.id) + ": " + info.name;
            if (ImGui::Selectable(text.c_str(), info.id == bindings.joystick)) {
                m_config.exporter.bindings.joystick = info.id;
                BindingsChanged();
            }
        }
        if (m_joysticks.empty()) {
            ImGui::TextDisabled("No controller connected");
        }
        ImGui::EndCombo();
    }

    // Same key or button both ways: each press would switch forward and back.
    const bool same_key = !bindings.key_next.empty() && bindings.key_next == bindings.key_prev;
    const bool same_button = bindings.button_next && bindings.button_next == bindings.button_prev;
    if (same_key || same_button) {
        ImGui::PushStyleColor(ImGuiCol_Text, kYellow);
        ImGui::TextWrapped("Next and Prev use the same %s.", same_key ? "key" : "button");
        ImGui::PopStyleColor();
    }
}

/* ── Live telemetry ────────────────────────────────────────────────────────── */

namespace {

/* The provider fills these fixed-size fields; don't trust a terminator. */
std::string FixedString(const char* text, size_t size) { return std::string(text, strnlen(text, size)); }

std::string GearText(int gear) {
    if (gear < 0) return "R";
    if (gear == 0) return "N";
    return std::to_string(gear);
}

/* "label  value" as two cells of the readout table. */
void Cell(const char* label, const std::string& value) {
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%s", label);
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(value.c_str());
}

std::string Format(const char* format, double value) {
    char text[32];
    std::snprintf(text, sizeof(text), format, value);
    return text;
}

}  // namespace

void GuiApp::DrawTelemetry() {
    ImGui::SeparatorText("Telemetry");
    if (!m_status.running || m_status.frames == 0) {
        ImGui::TextDisabled(m_status.running ? "Waiting for the first frame from the sim." : "Not streaming.");
        return;
    }

    // A quick check that data is flowing, without looking at the dash. Greyed
    // while the sim has stopped publishing (paused, in the garage).
    const NormalizedTelemetry& t = m_status.latest;
    ImGui::BeginDisabled(!m_status.telemetry_live);

    const std::string track = FixedString(t.track_name, sizeof(t.track_name));
    const std::string car = FixedString(t.car_model, sizeof(t.car_model));
    if (!track.empty() || !car.empty()) {
        ImGui::TextWrapped("%s%s%s", track.c_str(), (!track.empty() && !car.empty()) ? "  |  " : "", car.c_str());
    }

    // The gear large on the left, the numbers next to it.
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 3.0f);
    const std::string gear = GearText(t.gear);
    ImGui::TextUnformatted(gear.c_str());
    const float gear_width = ImGui::CalcTextSize("88").x;
    ImGui::PopFont();
    ImGui::SameLine(gear_width + ImGui::GetStyle().ItemSpacing.x * 3.0f);

    if (ImGui::BeginTable("readout", 4, ImGuiTableFlags_SizingStretchProp)) {
        Cell("RPM", std::to_string(t.rpm));
        Cell("Speed", Format("%.0f km/h", t.speed));
        Cell("Fuel", Format("%.1f L", t.fuel_remaining));
        Cell("Lap", t.total_laps > 0 ? std::to_string(t.current_lap) + " / " + std::to_string(t.total_laps)
                                     : std::to_string(t.current_lap));
        Cell("Pos", t.position > 0 ? std::to_string(t.position) + " / " + std::to_string(t.total_cars) : "-");
        Cell("Water", Format("%.0f C", t.water_temp));
        ImGui::EndTable();
    }
    ImGui::EndDisabled();
}

/* ── Log pane ──────────────────────────────────────────────────────────────── */

void GuiApp::PullLog() {
    for (LogLine& line : m_log.Since(m_log_seen)) {
        m_log_seen = line.seq;
        m_log_view.push_back({line.seq, line.level == LogLevel::kError, Stamp(line.time), std::move(line.text)});
        m_log_scroll_to_end = true;
    }
    while (m_log_view.size() > kLogBufferLines) {
        m_log_view.pop_front();
    }
}

void GuiApp::DrawLog(float height) {
    const float header = ImGui::GetFrameHeightWithSpacing();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Log");
    ImGui::SameLine();
    if (ImGui::SmallButton("Copy")) {
        std::string text;
        for (const ViewLine& line : m_log_view) text += line.stamp + "  " + line.text + "\n";
        ImGui::SetClipboardText(text.c_str());
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear")) {
        m_log_view.clear();
    }

    ImGui::BeginChild("log", ImVec2(0, height - header), ImGuiChildFlags_Borders,
                      ImGuiWindowFlags_HorizontalScrollbar);
    if (m_log_font) ImGui::PushFont(m_log_font, 0.0f);

    // Follow new lines only while already at the bottom, so scrolling up to read stays put.
    const bool at_end = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1.0f;

    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(m_log_view.size()));
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++) {
            const ViewLine& line = m_log_view[static_cast<size_t>(i)];
            ImGui::TextDisabled("%s", line.stamp.c_str());
            ImGui::SameLine();
            if (line.error) ImGui::PushStyleColor(ImGuiCol_Text, kRed);
            ImGui::TextUnformatted(line.text.c_str());
            if (line.error) ImGui::PopStyleColor();
        }
    }
    if (m_log_scroll_to_end && at_end) {
        ImGui::SetScrollHereY(1.0f);
    }
    m_log_scroll_to_end = false;

    if (m_log_font) ImGui::PopFont();
    ImGui::EndChild();
}
