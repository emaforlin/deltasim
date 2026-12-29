/**
 * @file ipc_protocol.h
 * @brief The messages of --ipc (#230): one JSON object per line, commands in, events out.
 *
 * The message set is docs/architecture/exporter-ipc.md. Only the text is here: what a
 * command does is ipc_server.h. Platform-free; tested in tests/exporter/test_ipc_protocol.cpp.
 */

#ifndef IPC_PROTOCOL_H
#define IPC_PROTOCOL_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "app/config/config_file.h"
#include "app/platform/devices.h"  // ComPortInfo, JoystickInfo, CapturedButton; no <windows.h>
#include "app/session/session_status.h"
#include "gui/log_buffer.h"

inline constexpr int kIpcProtocolVersion = 1;
inline constexpr size_t kIpcMaxLine = 64 * 1024;  // of an input line, without its end

/** Cuts the input into lines. Holds at most kIpcMaxLine bytes. */
class IpcLineReader {
 public:
    struct Line {
        std::string text;
        bool too_long = false;  // text is empty
    };

    /** @brief The lines completed by `bytes`, blank ones left out. A line over the limit is
     *         given once, as soon as it is, and the rest of it is dropped. */
    std::vector<Line> Feed(std::string_view bytes);

    /** @brief The last line, when it had no '\n'. */
    std::optional<Line> Finish();

 private:
    std::optional<Line> Take();

    std::string m_text;
    bool m_pending_cr = false;  // a '\r' that is part of the line unless a '\n' follows
    bool m_dropping = false;    // the rest of a line that was too long
};

enum class CaptureTarget { kKey, kButton };

struct IpcCommand {
    enum class Kind {
        kStart,
        kStop,
        kSend,
        kGetSettings,
        kSetSettings,
        kListPorts,
        kListJoysticks,
        kCapture,
        kCancelCapture,
        kCheckFirmware,
        kDownloadFirmware,
        kInstallFirmware,
        kCancel,
        kQuit,
    };
    Kind kind = Kind::kStart;
    std::string name;  // as in "cmd"
    std::optional<int> id;
    std::string line;      // kSend
    std::string settings;  // kSetSettings: the object, printed back to JSON
    CaptureTarget target = CaptureTarget::kKey;
};

struct IpcError {
    std::string cmd;  // empty: left out
    std::optional<int> id;
    std::string code, message;
};

/** @brief Read one line. Members a command does not use are ignored. */
std::variant<IpcCommand, IpcError> ParseIpcCommand(std::string_view line);

/** @brief `text` with each byte that is not part of well-formed UTF-8 replaced by U+FFFD. */
std::string ToValidUtf8(std::string_view text);

/** What the published firmware means for the connected dash. */
struct IpcFirmwareOffer {
    std::string version, action, message;
};

/** How a capture ended: cancelled, a virtual-key code, or a joystick button. */
using IpcCapture = std::variant<std::monostate, int, CapturedButton>;

/* One function per output line. Each gives the line without its '\n', in valid UTF-8. */
std::string HelloLine();
std::string ReplyLine(const IpcCommand& command);
std::string SettingsReplyLine(const IpcCommand& command, const SavedConfig& config);
std::string PortsReplyLine(const IpcCommand& command, const std::vector<ComPortInfo>& ports);
std::string JoysticksReplyLine(const IpcCommand& command, const std::vector<JoystickInfo>& joysticks);
std::string ErrorLine(const IpcError& error);
std::string StateLine(const SessionStatus& status);
/** A value the game does not have is null. */
std::string TelemetryLine(const NormalizedTelemetry& telemetry, double fps);
std::string LogEventLine(const LogLine& line);
std::string SettingsLine(const SavedConfig& config);
std::string CapturedLine(CaptureTarget target, const IpcCapture& capture);
/** An empty `error` is null. */
std::string FirmwareLine(std::string_view phase, const std::optional<IpcFirmwareOffer>& offer,
                         const std::string& error);
std::string ProgressLine(uint32_t acked, uint32_t total);
/** `report.outcome` is not kNone. */
std::string ResultLine(const FirmwareReport& report);

#endif /* IPC_PROTOCOL_H */
