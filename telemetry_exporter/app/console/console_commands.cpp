#include "console_commands.h"

#include <cctype>
#include <charconv>
#include <iostream>
#include <thread>
#include <utility>

namespace {

bool IsSpace(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }

std::string_view Trim(std::string_view s) {
    while (!s.empty() && IsSpace(s.front())) s.remove_prefix(1);
    while (!s.empty() && IsSpace(s.back())) s.remove_suffix(1);
    return s;
}

std::string ToLower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

ConsoleLine Error(std::string message) {
    ConsoleLine line;
    line.kind = ConsoleLineKind::kError;
    line.error = std::move(message);
    return line;
}

ConsoleLine Command(PendingCommand command) {
    ConsoleLine line;
    line.kind = ConsoleLineKind::kCommand;
    line.command = std::move(command);
    return line;
}

PendingCommand Make(system_cmd_ops_t cmd, std::vector<uint8_t> args = {}) {
    PendingCommand command;
    command.cmd = cmd;
    command.args = std::move(args);
    return command;
}

/* A whole-string unsigned decimal, no sign, no trailing junk. */
bool ParseUnsigned(std::string_view text, unsigned int* value) {
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), *value);
    return ec == std::errc() && end == text.data() + text.size();
}

}  // namespace

PendingCommand MakeSetSkin(std::string_view name) {
    return Make(SYS_CMD_SET_SKIN, std::vector<uint8_t>(name.begin(), name.end()));
}

PendingCommand MakeReloadSkin() { return Make(SYS_CMD_RELOAD_SKIN); }

PendingCommand MakeSetScreen(uint8_t index) { return Make(SYS_CMD_SET_SCREEN, {index}); }

PendingCommand MakeCycleScreen(int8_t delta) { return Make(SYS_CMD_CYCLE_SCREEN, {static_cast<uint8_t>(delta)}); }

PendingCommand MakeSetBacklight(uint8_t percent) { return Make(SYS_CMD_SET_BACKLIGHT, {percent}); }

PendingCommand MakeDebugOverlay(OverlayMode mode) {
    return Make(SYS_CMD_DEBUG_OVERLAY, {static_cast<uint8_t>(mode)});
}

PendingCommand MakeReboot() { return Make(SYS_CMD_REBOOT); }
PendingCommand MakeGetInfo() { return Make(SYS_CMD_GET_INFO); }
PendingCommand MakeGetCert() { return Make(SYS_CMD_GET_CERT); }

ConsoleLine ParseConsoleLine(std::string_view line) {
    line = Trim(line);
    if (line.empty()) {
        return {};
    }

    size_t verb_end = 0;
    while (verb_end < line.size() && !IsSpace(line[verb_end])) verb_end++;
    const std::string verb = ToLower(line.substr(0, verb_end));
    const std::string_view arg = Trim(line.substr(verb_end));

    if (verb == "help" || verb == "?") {
        ConsoleLine help;
        help.kind = ConsoleLineKind::kHelp;
        return help;
    }

    if (verb == "skin") {
        if (arg.empty()) {
            return Error("'skin' needs a skin name, e.g. 'skin dark'");
        }
        if (arg.size() > kConsoleSkinNameMax) {
            return Error("skin name is " + std::to_string(arg.size()) + " bytes; the most is " +
                         std::to_string(kConsoleSkinNameMax));
        }
        return Command(MakeSetSkin(arg));
    }

    if (verb == "page") {
        if (arg.empty()) {
            return Error("'page' needs a 0-based index, e.g. 'page 1'");
        }
        unsigned int index = 0;
        if (!ParseUnsigned(arg, &index) || index > UINT8_MAX) {
            return Error("page index must be a number from 0 to 255, got '" + std::string(arg) + "'");
        }
        return Command(MakeSetScreen(static_cast<uint8_t>(index)));
    }

    if (verb == "backlight") {
        const std::string value = ToLower(arg);
        if (value == "on") {
            return Command(MakeSetBacklight(100));
        }
        if (value == "off") {
            return Command(MakeSetBacklight(0));
        }
        unsigned int percent = 0;
        if (value.empty() || !ParseUnsigned(value, &percent) || percent > 100) {
            return Error("'backlight' takes on, off or a percentage from 0 to 100, got '" + std::string(arg) + "'");
        }
        return Command(MakeSetBacklight(static_cast<uint8_t>(percent)));
    }

    if (verb == "overlay") {
        const std::string value = ToLower(arg);
        if (value == "show") {
            return Command(MakeDebugOverlay(OverlayMode::kShow));
        }
        if (value == "hide") {
            return Command(MakeDebugOverlay(OverlayMode::kHide));
        }
        if (value == "toggle") {
            return Command(MakeDebugOverlay(OverlayMode::kToggle));
        }
        return Error("'overlay' takes show, hide or toggle, got '" + std::string(arg) + "'");
    }

    if (verb == "update-fw") {
        std::string_view path = arg;
        if (path.size() >= 2 && path.front() == '"' && path.back() == '"') {
            path = Trim(path.substr(1, path.size() - 2));
        }
        if (path.empty()) {
            return Error("'update-fw' needs the firmware image, e.g. 'update-fw fw.bin'");
        }
        ConsoleLine update;
        update.kind = ConsoleLineKind::kUpdateFirmware;
        update.path = std::string(path);
        return update;
    }

    if (verb == "reload" || verb == "next" || verb == "prev" || verb == "reboot") {
        if (!arg.empty()) {
            return Error("'" + verb + "' takes no argument");
        }
        if (verb == "reload") {
            return Command(MakeReloadSkin());
        }
        if (verb == "reboot") {
            return Command(MakeReboot());
        }
        return Command(MakeCycleScreen(verb == "next" ? 1 : -1));
    }

    return Error("unknown command '" + verb + "' (type 'help')");
}

std::string DescribeCommand(const PendingCommand& command) {
    switch (command.cmd) {
        case SYS_CMD_SET_SKIN:
            return "SET_SKIN " + std::string(command.args.begin(), command.args.end());
        case SYS_CMD_RELOAD_SKIN:
            return "RELOAD_SKIN";
        case SYS_CMD_SET_SCREEN:
            return "SET_SCREEN " + std::to_string(command.args.empty() ? 0 : command.args[0]);
        case SYS_CMD_CYCLE_SCREEN: {
            const int delta = command.args.empty() ? 0 : static_cast<int8_t>(command.args[0]);
            return std::string("CYCLE_SCREEN ") + (delta >= 0 ? "+" : "") + std::to_string(delta);
        }
        case SYS_CMD_SET_BACKLIGHT:
            return "SET_BACKLIGHT " + std::to_string(command.args.empty() ? 0 : command.args[0]) + "%";
        case SYS_CMD_DEBUG_OVERLAY:
            switch (command.args.empty() ? 0xFF : command.args[0]) {
                case static_cast<uint8_t>(OverlayMode::kHide):
                    return "DEBUG_OVERLAY hide";
                case static_cast<uint8_t>(OverlayMode::kShow):
                    return "DEBUG_OVERLAY show";
                case static_cast<uint8_t>(OverlayMode::kToggle):
                    return "DEBUG_OVERLAY toggle";
                default:
                    return "DEBUG_OVERLAY ?";
            }
        case SYS_CMD_REBOOT:
            return "REBOOT";
        case SYS_CMD_GET_INFO:
            return "GET_INFO";
        case SYS_CMD_GET_CERT:
            return "GET_CERT";
        default:
            return "command " + std::to_string(static_cast<int>(command.cmd));
    }
}

const char* ConsoleHelpText() {
    return "Console commands (each sent to the dash 3x; update-fw is a transfer):\n"
           "  skin <name>   switch to the skin in <skins root>/<name> on the SD card\n"
           "  reload        rebuild the active skin from the SD card\n"
           "  page <n>      show page n of the active skin (0-based)\n"
           "  next | prev   show the next / previous page\n"
           "  backlight on | off | <0-100>\n"
           "                switch the backlight (any level above 0 is on for now)\n"
           "  overlay show | hide | toggle\n"
           "                the render debug overlay (debug firmware builds only)\n"
           "  reboot        restart the dash\n"
           "  update-fw <file>\n"
           "                install a firmware image (fw.bin) on the dash; telemetry\n"
           "                pauses until the dash has it, and resumes on its own\n"
           "  help          this text\n";
}

void ConsoleCommands::Start() { std::thread(&ConsoleCommands::Run, this).detach(); }

std::deque<ConsoleLine> ConsoleCommands::Drain() {
    std::lock_guard<std::mutex> lock(m_mutex);
    return std::exchange(m_queue, {});
}

void ConsoleCommands::Run() {
    std::string text;
    while (std::getline(std::cin, text)) {
        ConsoleLine line = ParseConsoleLine(text);
        switch (line.kind) {
            case ConsoleLineKind::kEmpty:
                break;
            case ConsoleLineKind::kHelp:
                std::cout << ConsoleHelpText() << std::flush;
                break;
            case ConsoleLineKind::kError:
                std::cerr << "console: " << line.error << std::endl;
                break;
            case ConsoleLineKind::kCommand:
            case ConsoleLineKind::kUpdateFirmware: {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_queue.push_back(std::move(line));
                break;
            }
        }
    }
}
