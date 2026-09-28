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

ConsoleLine Command(system_cmd_ops_t cmd, std::vector<uint8_t> args = {}) {
    ConsoleLine line;
    line.kind = ConsoleLineKind::kCommand;
    line.command.cmd = cmd;
    line.command.args = std::move(args);
    return line;
}

}  // namespace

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
        return Command(SYS_CMD_SET_SKIN, std::vector<uint8_t>(arg.begin(), arg.end()));
    }

    if (verb == "screen") {
        if (arg.empty()) {
            return Error("'screen' needs a 0-based index, e.g. 'screen 1'");
        }
        unsigned int index = 0;
        const auto [end, ec] = std::from_chars(arg.data(), arg.data() + arg.size(), index);
        if (ec != std::errc() || end != arg.data() + arg.size() || index > UINT8_MAX) {
            return Error("screen index must be a number from 0 to 255, got '" + std::string(arg) + "'");
        }
        return Command(SYS_CMD_SET_SCREEN, {static_cast<uint8_t>(index)});
    }

    if (verb == "reload" || verb == "next" || verb == "prev") {
        if (!arg.empty()) {
            return Error("'" + verb + "' takes no argument");
        }
        if (verb == "reload") {
            return Command(SYS_CMD_RELOAD_SKIN);
        }
        const int8_t delta = (verb == "next") ? 1 : -1;
        return Command(SYS_CMD_CYCLE_SCREEN, {static_cast<uint8_t>(delta)});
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
        default:
            return "command " + std::to_string(static_cast<int>(command.cmd));
    }
}

const char* ConsoleHelpText() {
    return "Console commands (sent to the dash, 3x each):\n"
           "  skin <name>   switch to the skin in <skins root>/<name> on the SD card\n"
           "  reload        rebuild the active skin from the SD card\n"
           "  screen <n>    show screen n of the active skin (0-based)\n"
           "  next | prev   show the next / previous screen\n"
           "  help          this text\n";
}

void ConsoleCommands::Start() { std::thread(&ConsoleCommands::Run, this).detach(); }

std::deque<PendingCommand> ConsoleCommands::Drain() {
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
            case ConsoleLineKind::kCommand: {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_queue.push_back(std::move(line.command));
                break;
            }
        }
    }
}
