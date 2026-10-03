#include "gui_app.h"

#include <ctime>

#include "imgui.h"

namespace {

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

constexpr ImVec4 kErrorColor{1.0f, 0.45f, 0.4f, 1.0f};

}  // namespace

GuiApp::GuiApp() : m_config_path(DefaultConfigPath()), m_runner(m_log.Sink()) {
    ConfigLoad load = LoadConfigFile(m_config_path);
    m_config = std::move(load.config);
    m_log.Add(LogLevel::kInfo, "Settings: " + PathToUtf8(m_config_path));
    for (const std::string& warning : load.warnings) {
        m_log.Add(LogLevel::kError, "Settings: " + warning);
    }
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

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::Begin("main", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);

    DrawLog(ImGui::GetContentRegionAvail().y);

    ImGui::End();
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
            if (line.error) ImGui::PushStyleColor(ImGuiCol_Text, kErrorColor);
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
