
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <thread>

#include "acc_provider.h"
#include "console/console_commands.h"
#include "input/input_bindings.h"
#include "input/input_names.h"
#include "iracing_provider.h"
#include "recorder/recorder.h"
#include "serial/serial.h"
#include "telemetry_packer/telemetry_packer.h"
#include "telemetry_provider/telemetry_provider.h"

namespace {

/* One iteration of the poll loop, matching the ~60 Hz the sims publish at. */
constexpr auto kPollInterval = std::chrono::milliseconds(16);

/* A failed Tick() is routine — a paused sim, a torn read, a frame we polled
 * faster than the sim produced it. Only report a disconnect once it has lasted
 * about a second, otherwise the console fills with noise during normal driving. */
constexpr int kDisconnectReportTicks = 60;

/* How long --dump-vars waits for the sim to publish its first frame. */
constexpr int kDumpVarsTimeoutTicks = 300;

/* Fixed on the firmware side (fw/main/main.c), so there is nothing to negotiate. */
constexpr uint32_t kSerialBaud = 115200;

/* There is no ACK path, so every console command goes out this many times
 * back-to-back with the same seq; the dash drops the repeats (#46). */
constexpr int kCommandRepeats = 3;

struct Options {
    const char* record_path = nullptr;
    const char* game = nullptr;  // "acc" | "iracing"; null means autodetect
    bool dump_vars = false;
    const char* port = nullptr;
    // Screen-switch bindings: the name as typed plus the parsed code; empty/0 when unbound.
    std::string key_next, key_prev;
    int key_next_vk = 0, key_prev_vk = 0;
    int button_next = 0, button_prev = 0;  // 1-based
    int joystick = -1;                     // -1: first one connected
    bool valid = true;
};

void PrintUsage() {
    std::cout << "Usage: telemetry_exporter [--port <COMn>] [--game acc|iracing] [--record <path.trec>] "
                 "[--dump-vars]\n"
                 "                          [--key-next <key>] [--key-prev <key>]\n"
                 "                          [--button-next <n>] [--button-prev <n>] [--joystick <id>]\n"
                 "\n"
                 "  --port    COM port the dashboard is on, e.g. COM5. The \\\\.\\ prefix is\n"
                 "            added for you. Omit it to run without a dashboard attached,\n"
                 "            which is only useful together with --record.\n"
                 "  --game    Which simulator to read from. Omit to autodetect: the first\n"
                 "            one whose shared memory is available wins.\n"
                 "  --record  Capture every packet built to a .trec file, replayable with\n"
                 "            tools/telemetry_replay (see docs/e2e-test-plan.md).\n"
                 "  --dump-vars\n"
                 "            Print iRacing's telemetry variable table and exit. The set of\n"
                 "            variables depends on the car, so this is how you find out what\n"
                 "            a given car actually publishes.\n"
                 "  --key-next, --key-prev <key>\n"
                 "            Keyboard key that shows the next / previous dash screen. Works\n"
                 "            while the sim has focus, and the sim still gets the key. Keys:\n"
                 "            F1-F24, A-Z, 0-9, NUMPAD0-9, PAGEUP, PAGEDOWN, UP, DOWN, LEFT,\n"
                 "            RIGHT, HOME, END, INSERT, DELETE, TAB, SPACE, or a code like 0x70.\n"
                 "  --button-next, --button-prev <n>\n"
                 "            Wheel / button box / joystick button (1-32, numbered as in\n"
                 "            joy.cpl) that shows the next / previous dash screen.\n"
                 "  --joystick <id>\n"
                 "            Which joystick the buttons belong to (0-15). Omit to use the\n"
                 "            first one connected.\n"
                 "\n"
                 "While it runs, the exporter reads commands for the dash from stdin\n"
                 "(skin <name>, reload, screen <n>, next, prev). Type 'help' for details.\n";
}

/**
 * Turns a port name into something CreateFile() accepts.
 *
 * "COM1".."COM9" happen to open as-is, but COM10 and above only resolve through
 * the \\.\ device namespace, so everything gets the prefix and the caller can
 * type the port the way Device Manager shows it. An already-prefixed name (or a
 * path to anything else) is passed through untouched.
 */
std::string NormalizePortName(const char* port) {
    std::string name(port);

    if (name.rfind("\\\\.\\", 0) == 0) {
        return name;
    }

    const bool looks_like_com = name.size() > 3 && std::toupper(static_cast<unsigned char>(name[0])) == 'C' &&
                                std::toupper(static_cast<unsigned char>(name[1])) == 'O' &&
                                std::toupper(static_cast<unsigned char>(name[2])) == 'M';
    if (looks_like_com) {
        return "\\\\.\\" + name;
    }

    return name;
}

Options ParseArgs(int argc, char** argv) {
    Options opts;

    for (int i = 1; i < argc; i++) {
        const bool has_value = (i + 1 < argc);

        if (std::strcmp(argv[i], "--record") == 0 && has_value) {
            opts.record_path = argv[++i];
        } else if (std::strcmp(argv[i], "--game") == 0 && has_value) {
            opts.game = argv[++i];
        } else if (std::strcmp(argv[i], "--port") == 0 && has_value) {
            opts.port = argv[++i];
        } else if (std::strcmp(argv[i], "--dump-vars") == 0) {
            opts.dump_vars = true;
        } else if ((std::strcmp(argv[i], "--key-next") == 0 || std::strcmp(argv[i], "--key-prev") == 0) &&
                   has_value) {
            const bool next = std::strcmp(argv[i], "--key-next") == 0;
            const char* name = argv[++i];
            const std::optional<int> vk = ParseKeyName(name);
            if (!vk) {
                std::cerr << "Unknown key: " << name << std::endl;
                opts.valid = false;
                return opts;
            }
            std::string label(name);  // for the log: "key F9" however it was typed
            for (char& c : label) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            (next ? opts.key_next : opts.key_prev) = label;
            (next ? opts.key_next_vk : opts.key_prev_vk) = *vk;
        } else if ((std::strcmp(argv[i], "--button-next") == 0 || std::strcmp(argv[i], "--button-prev") == 0) &&
                   has_value) {
            const bool next = std::strcmp(argv[i], "--button-next") == 0;
            const char* text = argv[++i];
            const std::optional<int> button = ParseButtonNumber(text);
            if (!button) {
                std::cerr << "Button must be a number from 1 to " << kMaxJoystickButton << ", got " << text
                          << std::endl;
                opts.valid = false;
                return opts;
            }
            (next ? opts.button_next : opts.button_prev) = *button;
        } else if (std::strcmp(argv[i], "--joystick") == 0 && has_value) {
            const char* text = argv[++i];
            char* end = nullptr;
            const long id = std::strtol(text, &end, 10);
            if (*text == '\0' || *end != '\0' || id < 0 || id > 15) {
                std::cerr << "Joystick id must be a number from 0 to 15, got " << text << std::endl;
                opts.valid = false;
                return opts;
            }
            opts.joystick = static_cast<int>(id);
        } else {
            std::cerr << "Unrecognised or incomplete argument: " << argv[i] << std::endl;
            opts.valid = false;
            return opts;
        }
    }

    if (opts.game && std::strcmp(opts.game, "acc") != 0 && std::strcmp(opts.game, "iracing") != 0) {
        std::cerr << "Unknown game: " << opts.game << " (expected 'acc' or 'iracing')" << std::endl;
        opts.valid = false;
    }

    return opts;
}

/**
 * Picks the provider to run.
 *
 * With --game the choice is explicit and a failed Connect() is not fatal — the
 * provider keeps trying as the loop runs, so the exporter can be started before
 * the game. Without it, whichever simulator is already running wins; if neither
 * is, we settle on iRacing because it is the one that can attach late (ACCProvider
 * only opens its mappings inside Connect(), which nothing calls again).
 */
std::unique_ptr<IGameProvider> SelectProvider(const char* game) {
    if (game && std::strcmp(game, "acc") == 0) {
        return std::make_unique<ACCProvider>();
    }
    if (game && std::strcmp(game, "iracing") == 0) {
        return std::make_unique<IRacingProvider>();
    }

    auto iracing = std::make_unique<IRacingProvider>();
    if (iracing->Connect()) {
        std::cout << "Autodetected iRacing." << std::endl;
        return iracing;
    }

    auto acc = std::make_unique<ACCProvider>();
    if (acc->Connect()) {
        std::cout << "Autodetected ACC." << std::endl;
        return acc;
    }

    std::cout << "No simulator running yet; waiting for iRacing." << std::endl;
    return iracing;
}

int RunDumpVars() {
    IRacingProvider iracing;
    if (!iracing.Connect()) {
        std::cerr << "Could not open iRacing's shared memory. Is the sim running?" << std::endl;
        return 1;
    }

    /* The variable table only exists once the sim has published a frame, so poll
     * until one arrives rather than dumping an empty table. */
    NormalizedTelemetry telemetry{};
    for (int i = 0; i < kDumpVarsTimeoutTicks; i++) {
        if (iracing.Poll(telemetry)) {
            iracing.DumpVars(std::cout);
            return 0;
        }
        std::this_thread::sleep_for(kPollInterval);
    }

    std::cerr << "iRacing published no telemetry within 5 s. Is a session loaded?" << std::endl;
    return 1;
}

/**
 * Sends one command to the dash, repeated kCommandRepeats times with the same
 * seq, and records every copy so a replay reproduces the switch. `source` says
 * what triggered it ("console", "key F9", ...) for the log line.
 *
 * Runs on the main thread, between telemetry ticks, so a command frame never
 * lands in the middle of a telemetry frame on the wire.
 */
void SendDashCommand(const PendingCommand& command, const std::string& source, uint8_t seq, Serial* serial,
                     Recorder* recorder) {
    uint8_t pkt_buf[TELEMETRY_MAX_FRAME_SIZE];
    size_t pkt_len = 0;
    if (!BuildSystemCommandPacket(command.cmd, seq, command.args.data(), static_cast<uint8_t>(command.args.size()),
                                  pkt_buf, &pkt_len)) {
        std::cerr << source << ": could not build " << DescribeCommand(command) << std::endl;
        return;
    }

    if (!serial && !recorder) {
        std::cout << source << ": " << DescribeCommand(command) << ", but there is no --port to send it to."
                  << std::endl;
        return;
    }

    for (int i = 0; i < kCommandRepeats; i++) {
        if (serial) serial->write(pkt_buf, pkt_len);
        if (recorder) recorder->write(pkt_buf, pkt_len);
    }
    std::cout << source << ": sent " << DescribeCommand(command) << " (seq " << static_cast<int>(seq) << ")"
              << std::endl;
}

PendingCommand CycleScreen(int8_t delta) {
    PendingCommand command;
    command.cmd = SYS_CMD_CYCLE_SCREEN;
    command.args = {static_cast<uint8_t>(delta)};
    return command;
}

InputBindings MakeInputBindings(const Options& opts) {
    InputBindings bindings(opts.joystick);
    if (opts.key_next_vk) bindings.BindKey(opts.key_next_vk, opts.key_next, CycleScreen(+1));
    if (opts.key_prev_vk) bindings.BindKey(opts.key_prev_vk, opts.key_prev, CycleScreen(-1));
    if (opts.button_next) bindings.BindButton(opts.button_next, CycleScreen(+1));
    if (opts.button_prev) bindings.BindButton(opts.button_prev, CycleScreen(-1));
    return bindings;
}

}  // namespace

int main(int argc, char** argv) {
    Options opts = ParseArgs(argc, argv);
    if (!opts.valid) {
        PrintUsage();
        return 1;
    }

    if (opts.dump_vars) {
        if (opts.game && std::strcmp(opts.game, "acc") == 0) {
            std::cerr << "--dump-vars only applies to iRacing; ACC's layout is a fixed struct." << std::endl;
            return 1;
        }
        return RunDumpVars();
    }

    std::unique_ptr<IGameProvider> game = SelectProvider(opts.game);

    if (game->Connect()) {
        std::cout << "Connected to " << game->Name() << "!" << std::endl;
    } else {
        // Not fatal: the loop keeps polling so the game can be started afterwards.
        std::cerr << "Could not connect to " << game->Name() << ". Is the game running?" << std::endl;
    }

    // Captures every packet the exporter builds, independent of whether a
    // dashboard is connected over serial, so a real driving session can be
    // replayed later (tools/telemetry_replay.c) for E2E tests without needing the
    // game running every time. See docs/e2e-test-plan.md.
    std::unique_ptr<Recorder> recorder;
    if (opts.record_path) {
        recorder = std::make_unique<Recorder>(opts.record_path);
        if (!recorder->isOpen()) {
            std::cerr << "Failed to open recording file: " << opts.record_path << std::endl;
            recorder.reset();
        } else {
            std::cout << "Recording telemetry to " << opts.record_path << std::endl;
        }
    }

    /* Without --port nothing is transmitted; that only makes sense while
     * recording, so say so rather than looking like a silent success. A port
     * that was asked for but won't open is fatal — there is no reconnect logic,
     * so the run would produce nothing. */
    std::unique_ptr<Serial> serial;
    if (opts.port) {
        const std::string port = NormalizePortName(opts.port);
        serial = std::make_unique<Serial>(port.c_str(), kSerialBaud);
        if (!serial->isOpen()) {
            std::cerr << "Failed to open serial port " << port << " at " << kSerialBaud << " baud." << std::endl;
            return 1;
        }
        std::cout << "Sending telemetry to " << port << " at " << kSerialBaud << " baud." << std::endl;
    } else if (!recorder) {
        std::cout << "No --port given: telemetry will be read but not sent anywhere." << std::endl;
    }

    TelemetryProvider telemetry(game.get(), serial.get(), recorder.get());

    /* Seeded randomly, not from 0: the dash remembers recent (COMMAND, SEQ)
     * pairs across an exporter restart and would drop a fresh run's first
     * commands as repeats (see BuildSystemCommandPacket). */
    uint8_t command_seq = static_cast<uint8_t>(std::random_device{}());
    ConsoleCommands console;
    console.Start();

    InputBindings input = MakeInputBindings(opts);
    if (!input.Empty()) {
        std::cout << "Screen bindings:\n" << input.Describe() << std::flush;
    }

    std::cout << "Reading telemetry... (Ctrl-C to stop; type 'help' for dash commands)" << std::endl;

    /* The loop no longer ends on the first failed Tick(). Leaving the car for the
     * garage, pausing, or sitting in the menus all make Poll() return false
     * legitimately, and quitting there would end a recording mid-session.
     * Ctrl-C is the way out; the recorder flushes every packet, so the .trec is
     * intact even though its destructor never runs. */
    int consecutive_failures = 0;
    bool reported_disconnect = false;

    while (true) {
        /* Before Tick(), and whether or not a game is running, so skins can be
         * switched with no sim open. */
        for (const PendingCommand& command : console.Drain()) {
            SendDashCommand(command, "console", command_seq++, serial.get(), recorder.get());
        }
        for (const TriggeredCommand& triggered : input.Poll()) {
            SendDashCommand(triggered.command, triggered.source, command_seq++, serial.get(), recorder.get());
        }

        if (telemetry.Tick()) {
            if (reported_disconnect) {
                std::cout << game->Name() << " telemetry resumed." << std::endl;
                reported_disconnect = false;
            }
            consecutive_failures = 0;
        } else if (!reported_disconnect && ++consecutive_failures >= kDisconnectReportTicks) {
            std::cout << "Waiting for " << game->Name() << " telemetry..." << std::endl;
            reported_disconnect = true;
        }

        std::this_thread::sleep_for(kPollInterval);
    }

    return 0;
}
