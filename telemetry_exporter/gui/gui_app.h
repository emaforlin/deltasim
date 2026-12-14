/**
 * @file gui_app.h
 * @brief Everything telemetry_exporter_gui shows and does, one ImGui frame at
 *        a time (#56). main_gui.cpp owns the window and the frame loop.
 *
 * Threads: Draw() runs on the GUI thread. The session runs on SessionRunner's
 * worker, and the two meet only through SessionRunner (commands in, status
 * out) and LogBuffer (log lines out).
 */

#ifndef GUI_APP_H
#define GUI_APP_H

#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <string>

#include <vector>

#include "app/config/config_file.h"
#include "log_buffer.h"
#include "app/platform/devices.h"
#include "rate_meter.h"
#include "app/session/session_runner.h"
#include "app/update/firmware_updater.h"

struct ImFont;

class GuiApp {
 public:
    /**
     * @brief Load the settings (their warnings go to the log) and start the firmware check. No ImGui yet.
     * @param args the command line without argv[0]: --update-url <base> (#128).
     */
    explicit GuiApp(const std::vector<std::string>& args = {});
    GuiApp(const GuiApp&) = delete;
    GuiApp& operator=(const GuiApp&) = delete;

    /** @brief Where to put the window: the saved placement. */
    const WindowPlacement& SavedWindow() const { return m_config.window; }

    /** @brief The font for the log pane; null keeps the default. Set once ImGui is up. */
    void SetLogFont(ImFont* font) { m_log_font = font; }

    /** @brief One frame of the whole window. */
    void Draw();

    /** @brief Stop streaming and save the settings, with the window's last placement. */
    void Shutdown(const WindowPlacement& window);

 private:
    struct ViewLine {
        uint64_t seq;
        bool error;
        std::string stamp;  // "HH:MM:SS"
        std::string text;
    };

    void Save();
    void StartStreaming();
    void StopStreaming();

    /* Each draws one part of the window. */
    void DrawStatusBar();
    void DrawConnection();
    void DrawCommands();
    void DrawFirmwareLine();  // the firmware offer, at the top of the Dash panel
    void ApplySkin();
    void DrawBindings();
    void DrawTelemetry();

    /* Which binding a running capture fills in. */
    enum class CaptureTarget { kNone, kKeyNext, kKeyPrev, kButtonNext, kButtonPrev };
    void PollCapture();
    void StartCapture(CaptureTarget target);
    void CancelCapture();
    void BindingsChanged();
    /** Hand a finished download to the session, if it can still take it. */
    void TakeVerifiedFirmware();
    void DrawBindingRow(const char* label, const std::string& value, CaptureTarget target);
    std::string JoystickLabel(int joystick) const;

    /** Queue a command for the dash; it goes out on the worker's next tick. */
    void Send(PendingCommand command) { m_runner.Enqueue(std::move(command), "gui"); }
    void PullLog();
    void DrawLog(float height);

    /* A label in the left column of a panel; the widget after it fills the rest. */
    void Row(const char* label) const;
    std::string PortLabel(const std::string& port) const;

    std::filesystem::path m_config_path;
    SavedConfig m_config;

    LogBuffer m_log;         // before m_runner: the runner's sink writes into it
    SessionRunner m_runner;  // destroyed before m_log; that stops its worker
    /* After m_log: its thread logs into it. Null when the check is off. */
    std::unique_ptr<FirmwareUpdater> m_updater;

    SessionStatus m_status;  // this frame's copy
    RateMeter m_rate;
    std::string m_start_error;  // why the last Start failed, until the next one
    std::vector<ComPortInfo> m_ports;
    float m_label_width = 0.0f;

    int m_page_index = 0;       // the Page # box
    std::string m_skin;         // the skin box; starts at the most recent skin
    bool m_ask_reboot = false;  // open the confirmation this frame

    std::vector<JoystickInfo> m_joysticks;
    KeyCapture m_key_capture;
    ButtonCapture m_button_capture;
    CaptureTarget m_capture = CaptureTarget::kNone;

    std::deque<ViewLine> m_log_view;  // the GUI thread's copy, what the pane draws
    uint64_t m_log_seen = 0;
    bool m_log_scroll_to_end = false;
    ImFont* m_log_font = nullptr;

    bool m_save_failed_reported = false;
};

#endif /* GUI_APP_H */
