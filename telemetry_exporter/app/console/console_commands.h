/**
 * @file console_commands.h
 * @brief stdin console for sending system commands to the dash while streaming.
 *
 * On Windows a COM port is exclusive, so while the exporter streams no other
 * process can reach the dash. The console is the host-side trigger for skin
 * and page switching (docs/architecture/skin-switch.md):
 *
 *   skin <name>   SET_SKIN       page <n>      SET_SCREEN
 *   reload        RELOAD_SKIN    next / prev   CYCLE_SCREEN +1 / -1
 *   backlight ... SET_BACKLIGHT  overlay ...   DEBUG_OVERLAY
 *   reboot        REBOOT
 *   update-fw <file>  ExporterSession::UpdateFirmware(): the image over XFER (#125)
 *
 * A reader thread parses lines into a queue; the main loop drains it and does
 * the sending, so command frames never interleave with telemetry frames.
 */

#ifndef CONSOLE_COMMANDS_H
#define CONSOLE_COMMANDS_H

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "telemetry_protocol.h"

/* Longest skin name, in bytes. Mirrors SKIN_CATALOG_NAME_MAX on the dash, which
 * is the width of the SET_SKIN wire argument. Only the length is checked here;
 * the dash does the real validation and logs why it rejected a name. */
constexpr size_t kConsoleSkinNameMax = 32;

/** A system command ready for BuildSystemCommandPacket(); the seq is added at send time. */
struct PendingCommand {
    system_cmd_ops_t cmd = SYS_CMD_NOP;
    std::vector<uint8_t> args;
};

/* DEBUG_OVERLAY's argument, as fw/main/main.c reads it. */
enum class OverlayMode : uint8_t {
    kHide = 0,
    kShow = 1,
    kToggle = 2,
};

/* Builders for every command the dash acts on. They only lay out the bytes;
 * range checks on user input (skin name length, page index) are the
 * parser's, and the GUI's. */
PendingCommand MakeSetSkin(std::string_view name);
PendingCommand MakeReloadSkin();
PendingCommand MakeSetScreen(uint8_t index);
PendingCommand MakeCycleScreen(int8_t delta);
PendingCommand MakeSetBacklight(uint8_t percent);  // 0..100; the dash only does off / on for now
PendingCommand MakeDebugOverlay(OverlayMode mode);
PendingCommand MakeReboot();
PendingCommand MakeGetInfo();  // the dash answers with DEVICE_INFO (#122); sent by the session on every port open
PendingCommand MakeGetCert();  // the dash answers with DEVICE_CERT (#181); sent by the session

enum class ConsoleLineKind {
    kEmpty,           // blank line, nothing to do
    kHelp,            // "help" or "?"
    kCommand,         // `command` holds the parsed command
    kError,           // `error` says what was wrong with the line
    kUpdateFirmware,  // "update-fw <file>": `path` names the image
};

struct ConsoleLine {
    ConsoleLineKind kind = ConsoleLineKind::kEmpty;
    PendingCommand command;
    std::string error;
    std::string path;  // kUpdateFirmware: as typed, trimmed, one pair of surrounding quotes removed
};

/**
 * @brief Parse one console line. Pure: no I/O, no state.
 *
 * Verbs are case-insensitive. A skin name is passed through as typed, only
 * trimmed, because it names a directory on the dash's SD card. SET_SKIN carries
 * just the name bytes: the frame LENGTH gives their count, so nothing is padded
 * (see tests/exporter/test_telemetry_packer.cpp). update-fw's path is the rest
 * of the line, spaces included; quotes around it (Explorer's "Copy as path")
 * are dropped.
 */
ConsoleLine ParseConsoleLine(std::string_view line);

/** @brief Human-readable name of a command, for log lines ("SET_SKIN dark"). */
std::string DescribeCommand(const PendingCommand& command);

/** @brief The text printed for "help". */
const char* ConsoleHelpText();

/**
 * @brief Reads stdin on a background thread and queues the lines it parses.
 *
 * Help and parse errors are answered from the reader thread; everything that
 * touches the serial port happens on the caller's thread, through Drain().
 */
class ConsoleCommands {
 public:
    ConsoleCommands() = default;
    ConsoleCommands(const ConsoleCommands&) = delete;
    ConsoleCommands& operator=(const ConsoleCommands&) = delete;

    /**
     * @brief Start the reader thread.
     *
     * The thread is detached: it spends its life blocked in std::getline, which
     * nothing portable can interrupt, and the exporter only ends with Ctrl-C.
     * It ends by itself when stdin reaches EOF. The object must outlive it, so
     * create it for the whole run of main().
     */
    void Start();

    /** @brief Take every line queued since the last call, oldest first: each a
     *         kCommand or a kUpdateFirmware. */
    std::deque<ConsoleLine> Drain();

 private:
    void Run();

    std::mutex m_mutex;
    std::deque<ConsoleLine> m_queue;
};

#endif /* CONSOLE_COMMANDS_H */
