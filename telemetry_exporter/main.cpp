
#include <chrono>
#include <cstring>
#include <iostream>
#include <memory>
#include <thread>

#include "acc_provider.h"
#include "iracing_provider.h"
#include "recorder/recorder.h"
#include "telemetry_provider.h"

namespace {

/* One iteration of the poll loop, matching the ~60 Hz the sims publish at. */
constexpr auto kPollInterval = std::chrono::milliseconds(16);

/* A failed Tick() is routine — a paused sim, a torn read, a frame we polled
 * faster than the sim produced it. Only report a disconnect once it has lasted
 * about a second, otherwise the console fills with noise during normal driving. */
constexpr int kDisconnectReportTicks = 60;

/* How long --dump-vars waits for the sim to publish its first frame. */
constexpr int kDumpVarsTimeoutTicks = 300;

struct Options {
    const char* record_path = nullptr;
    const char* game = nullptr;  // "acc" | "iracing"; null means autodetect
    bool dump_vars = false;
    bool valid = true;
};

void PrintUsage() {
    std::cout << "Usage: telemetry_exporter [--game acc|iracing] [--record <path.trec>] [--dump-vars]\n"
                 "\n"
                 "  --game    Which simulator to read from. Omit to autodetect: the first\n"
                 "            one whose shared memory is available wins.\n"
                 "  --record  Capture every packet built to a .trec file, replayable with\n"
                 "            tools/telemetry_replay (see docs/e2e-test-plan.md).\n"
                 "  --dump-vars\n"
                 "            Print iRacing's telemetry variable table and exit. The set of\n"
                 "            variables depends on the car, so this is how you find out what\n"
                 "            a given car actually publishes.\n";
}

Options ParseArgs(int argc, char** argv) {
    Options opts;

    for (int i = 1; i < argc; i++) {
        const bool has_value = (i + 1 < argc);

        if (std::strcmp(argv[i], "--record") == 0 && has_value) {
            opts.record_path = argv[++i];
        } else if (std::strcmp(argv[i], "--game") == 0 && has_value) {
            opts.game = argv[++i];
        } else if (std::strcmp(argv[i], "--dump-vars") == 0) {
            opts.dump_vars = true;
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

    // Serial serial("\\\\.\\COM5", 115200);
    // if (!serial.isOpen()) {
    //   std::cerr << "Failed to open serial port" << std::endl;
    // }
    // TelemetryProvider telemetry(game.get(), &serial, recorder.get());

    TelemetryProvider telemetry(game.get(), nullptr, recorder.get());  // Use &serial when ready

    std::cout << "Reading telemetry... (Ctrl-C to stop)" << std::endl;

    /* The loop no longer ends on the first failed Tick(). Leaving the car for the
     * garage, pausing, or sitting in the menus all make Poll() return false
     * legitimately, and quitting there would end a recording mid-session.
     * Ctrl-C is the way out; the recorder flushes every packet, so the .trec is
     * intact even though its destructor never runs. */
    int consecutive_failures = 0;
    bool reported_disconnect = false;

    while (true) {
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
