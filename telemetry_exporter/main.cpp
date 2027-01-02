
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "app/console/console_commands.h"
#include "common/exporter_config.h"
#include "app/input/input_names.h"
#include "app/ipc/ipc_main.h"
#include "iracing_provider.h"
#include "app/session/exporter_session.h"

namespace {

/* How long --dump-vars waits for the sim to publish its first frame. */
constexpr int kDumpVarsTimeoutTicks = 300;

struct Options {
    ExporterConfig config;
    bool dump_vars = false;
    bool valid = true;
};

void PrintUsage() {
    std::cout << "Usage: telemetry_exporter [--port <COMn>|auto] [--game acc|iracing] [--record <path.trec>] "
                 "[--dump-vars]\n"
                 "                          [--key-next <key>] [--key-prev <key>]\n"
                 "                          [--button-next <n>] [--button-prev <n>] [--joystick <id>]\n"
                 "\n"
                 "  --port    COM port the dashboard is on, e.g. COM5. The \\\\.\\ prefix is\n"
                 "            added for you. Omit it to run without a dashboard attached,\n"
                 "            which is only useful together with --record. 'auto' looks for the\n"
                 "            dash on every port, and finds it again if it moves.\n"
                 "  --game    Which simulator to read from. Omit to autodetect: the first\n"
                 "            one whose shared memory is available wins.\n"
                 "  --record  Capture every packet built to a .trec file, replayable with\n"
                 "            tools/telemetry_replay (see docs/guides/e2e-test-plan.md).\n"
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
                 "(skin <name>, reload, page <n>, next, prev, backlight, overlay, reboot,\n"
                 "update-fw <file>). Type 'help' for details.\n"
                 "\n"
                 "  --ipc [--update-url <base>]\n"
                 "            Must come first. Takes JSON lines on stdin and answers with JSON\n"
                 "            lines on stdout, for the Companion app\n"
                 "            (docs/architecture/exporter-ipc.md).\n";
}

Options ParseArgs(int argc, char** argv) {
    Options opts;
    ExporterConfig& config = opts.config;
    const char* game = nullptr;

    for (int i = 1; i < argc; i++) {
        const bool has_value = (i + 1 < argc);

        if (std::strcmp(argv[i], "--record") == 0 && has_value) {
            config.record_path = argv[++i];
        } else if (std::strcmp(argv[i], "--game") == 0 && has_value) {
            game = argv[++i];
        } else if (std::strcmp(argv[i], "--port") == 0 && has_value) {
            config.port = argv[++i];
        } else if (std::strcmp(argv[i], "--dump-vars") == 0) {
            opts.dump_vars = true;
        } else if ((std::strcmp(argv[i], "--key-next") == 0 || std::strcmp(argv[i], "--key-prev") == 0) &&
                   has_value) {
            const bool next = std::strcmp(argv[i], "--key-next") == 0;
            const char* name = argv[++i];
            // Checked here too, so a typo stops the CLI before anything starts.
            if (!ParseKeyName(name)) {
                std::cerr << "Unknown key: " << name << std::endl;
                opts.valid = false;
                return opts;
            }
            (next ? config.bindings.key_next : config.bindings.key_prev) = name;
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
            (next ? config.bindings.button_next : config.bindings.button_prev) = *button;
        } else if (std::strcmp(argv[i], "--joystick") == 0 && has_value) {
            const char* text = argv[++i];
            char* end = nullptr;
            const long id = std::strtol(text, &end, 10);
            if (*text == '\0' || *end != '\0' || id < 0 || id > 15) {
                std::cerr << "Joystick id must be a number from 0 to 15, got " << text << std::endl;
                opts.valid = false;
                return opts;
            }
            config.bindings.joystick = static_cast<int>(id);
        } else {
            std::cerr << "Unrecognised or incomplete argument: " << argv[i] << std::endl;
            opts.valid = false;
            return opts;
        }
    }

    if (!game) {
        config.game = GameChoice::kAuto;
    } else if (std::strcmp(game, "acc") == 0) {
        config.game = GameChoice::kAcc;
    } else if (std::strcmp(game, "iracing") == 0) {
        config.game = GameChoice::kIRacing;
    } else {
        std::cerr << "Unknown game: " << game << " (expected 'acc' or 'iracing')" << std::endl;
        opts.valid = false;
    }

    return opts;
}

/* With no dashboard attached the CLI shows a few values instead, a quick check
 * that a provider's mapping works (providers/README.md). */
void PrintDebugView(const NormalizedTelemetry& telemetry) {
    std::system("cls");
    std::cout << "Car: " << telemetry.car_id << std::endl
              << "Speed: " << telemetry.speed << " km/h" << std::endl
              << "Lap: " << telemetry.current_lap << std::endl
              << "ABS: " << telemetry.abs_level << std::endl;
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
        std::this_thread::sleep_for(kSessionTickInterval);
    }

    std::cerr << "iRacing published no telemetry within 5 s. Is a session loaded?" << std::endl;
    return 1;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "--ipc") == 0) {
        return RunIpc(std::vector<std::string>(argv + 2, argv + argc));
    }

    Options opts = ParseArgs(argc, argv);
    if (!opts.valid) {
        PrintUsage();
        return 1;
    }

    if (opts.dump_vars) {
        if (opts.config.game == GameChoice::kAcc) {
            std::cerr << "--dump-vars only applies to iRacing; ACC's layout is a fixed struct." << std::endl;
            return 1;
        }
        return RunDumpVars();
    }

    ExporterSession session(ConsoleLogSink());
    if (!session.Start(opts.config)) {
        return 1;
    }

    ConsoleCommands console;
    console.Start();

    std::cout << "Reading telemetry... (Ctrl-C to stop; type 'help' for dash commands)" << std::endl;

    /* Ctrl-C is the way out; the recorder flushes every packet, so the .trec is
     * intact even though its destructor never runs. */
    while (true) {
        for (const ConsoleLine& line : console.Drain()) {
            if (line.kind == ConsoleLineKind::kUpdateFirmware) {
                session.UpdateFirmware(line.path);
            } else {
                session.Send(line.command, "console");
            }
        }
        if (session.Tick() && opts.config.port.empty()) {
            PrintDebugView(session.Status().latest);
        }
        std::this_thread::sleep_for(kSessionTickInterval);
    }

    return 0;
}
