#include "exporter_session.h"

#include <cctype>
#include <optional>
#include <random>
#include <utility>
#include <variant>

#include "acc_provider.h"
#include "app/config/car_skin_map.h"
#include "app/input/input_bindings.h"
#include "app/input/input_names.h"
#include "io/packer/telemetry_packer.h"
#include "io/recorder/recorder.h"
#include "io/serial/serial.h"
#include "iracing_provider.h"
#include "pipeline/telemetry_pump.h"

namespace {

/* A failed Tick() is routine — a paused sim, a torn read, a frame we polled
 * faster than the sim produced it. Only report a disconnect once it has lasted
 * about a second, otherwise the log fills with noise during normal driving. */
constexpr int kDisconnectReportTicks = 60;

/* How often a lost serial port is tried again, in ticks (~1 s). A USB serial
 * device comes back within a couple of seconds of being plugged in. */
constexpr int kSerialReopenTicks = 60;

/* Fixed on the firmware side (fw/main/main.c), so there is nothing to negotiate. */
constexpr uint32_t kSerialBaud = 115200;

/* There is no ACK path, so every command goes out this many times back-to-back
 * with the same seq; the dash drops the repeats (#46). */
constexpr int kCommandRepeats = 3;

/* What the dash sends back is read once per tick in chunks of this size, at
 * most kDashReadsPerTick of them: 115200 baud is ~185 bytes per 16 ms tick, so
 * one read is the usual case and the cap only bounds a backlog. */
constexpr size_t kDashReadChunk = 256;
constexpr int kDashReadsPerTick = 8;

/**
 * Turns a port name into something CreateFile() accepts.
 *
 * "COM1".."COM9" happen to open as-is, but COM10 and above only resolve through
 * the \\.\ device namespace, so everything gets the prefix and the caller can
 * type the port the way Device Manager shows it. An already-prefixed name (or a
 * path to anything else) is passed through untouched.
 */
std::string NormalizePortName(const std::string& name) {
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

std::string ToUpper(std::string text) {
    for (char& c : text) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return text;
}

}  // namespace

ExporterSession::ExporterSession(LogSink log) : m_log(std::move(log)) {}

ExporterSession::~ExporterSession() { Stop(); }

/**
 * Picks the provider to run.
 *
 * With an explicit game a failed Connect() is not fatal — the provider keeps
 * trying as the loop runs, so the exporter can be started before the game.
 * On auto, whichever simulator is already running wins; if neither is, we
 * settle on iRacing because it is the one that can attach late (ACCProvider
 * only opens its mappings inside Connect(), which nothing calls again).
 */
std::unique_ptr<IGameProvider> ExporterSession::SelectProvider(GameChoice game) {
    if (game == GameChoice::kAcc) {
        return std::make_unique<ACCProvider>();
    }
    if (game == GameChoice::kIRacing) {
        return std::make_unique<IRacingProvider>();
    }

    auto iracing = std::make_unique<IRacingProvider>();
    if (iracing->Connect()) {
        Log("Autodetected iRacing.");
        return iracing;
    }

    auto acc = std::make_unique<ACCProvider>();
    if (acc->Connect()) {
        Log("Autodetected ACC.");
        return acc;
    }

    Log("No simulator running yet; waiting for iRacing.");
    return iracing;
}

bool ExporterSession::Start(const ExporterConfig& config) {
    Stop();

    m_game = SelectProvider(config.game);
    if (m_game->Connect()) {
        Log(std::string("Connected to ") + m_game->Name() + "!");
    } else {
        // Not fatal: Tick() keeps polling so the game can be started afterwards.
        LogError(std::string("Could not connect to ") + m_game->Name() + ". Is the game running?");
    }

    // Captures every packet the exporter builds, independent of whether a
    // dashboard is connected over serial, so a real driving session can be
    // replayed later (tools/telemetry_replay.c) for E2E tests without needing the
    // game running every time. See docs/guides/e2e-test-plan.md.
    if (!config.record_path.empty()) {
        m_recorder = std::make_unique<Recorder>(config.record_path.c_str());
        if (!m_recorder->isOpen()) {
            LogError("Failed to open recording file: " + config.record_path);
            m_recorder.reset();
        } else {
            Log("Recording telemetry to " + config.record_path);
        }
    }

    /* Without a port nothing is transmitted; that only makes sense while
     * recording, so say so rather than looking like a silent success. A port
     * that won't open at start fails the start: that is a wrong name or a dash
     * that isn't plugged in, and waiting would look like a silent success.
     * Once running, a port that goes away is reopened (CheckSerial()). */
    if (!config.port.empty()) {
        const std::string port = NormalizePortName(config.port);
        m_serial = std::make_unique<Serial>(port.c_str(), kSerialBaud);
        if (!m_serial->isOpen()) {
            LogError("Failed to open serial port " + port + " at " + std::to_string(kSerialBaud) + " baud.");
            Stop();
            return false;
        }
        m_port = port;
        Log("Sending telemetry to " + port + " at " + std::to_string(kSerialBaud) + " baud.");
    } else if (!m_recorder) {
        Log("No --port given: telemetry will be read but not sent anywhere.");
    }

    m_telemetry = std::make_unique<TelemetryPump>(m_game.get(), m_serial.get(), m_recorder.get());

    /* Seeded randomly, not from 0: the dash remembers recent (COMMAND, SEQ)
     * pairs across an exporter restart and would drop a fresh run's first
     * commands as repeats (see BuildSystemCommandPacket). */
    m_command_seq = static_cast<uint8_t>(std::random_device{}());
    m_consecutive_failures = 0;
    m_reported_disconnect = false;
    m_frames = 0;
    m_serial_lost = false;
    m_ticks_until_reopen = 0;

    m_car_skins = std::make_unique<CarSkinSwitcher>(config.car_skins);
    if (!m_car_skins->Empty()) {
        Log("Switching skins by car (" + std::to_string(config.car_skins.size()) + " mapped).");
    }

    SetBindings(config.bindings);
    if (m_serial) {
        AskDashInfo();
    }
    return true;
}

void ExporterSession::Stop() {
    // TelemetryPump holds raw pointers to the others, so it goes first.
    m_telemetry.reset();
    m_car_skins.reset();
    m_input.reset();
    m_serial.reset();
    m_recorder.reset();
    m_game.reset();
    m_port.clear();
    m_dash_reader.Reset();
    m_dash_info = DashInfoTracker{};
}

void ExporterSession::SetBindings(const ScreenBindings& bindings) {
    m_bindings = bindings;
    if (!Running()) {
        return;  // Start() builds them
    }

    auto input = std::make_unique<InputBindings>(bindings.joystick, m_log);
    const auto bind_key = [&](const std::string& name, int8_t delta) {
        if (name.empty()) return;
        const std::optional<int> vk = ParseKeyName(name);
        if (!vk) {
            LogError("Unknown key: " + name);
            return;
        }
        input->BindKey(*vk, ToUpper(name), MakeCycleScreen(delta));
    };
    bind_key(bindings.key_next, +1);
    bind_key(bindings.key_prev, -1);
    if (bindings.button_next) input->BindButton(bindings.button_next, MakeCycleScreen(+1));
    if (bindings.button_prev) input->BindButton(bindings.button_prev, MakeCycleScreen(-1));

    if (!input->Empty()) {
        std::string banner = "Screen bindings:\n" + input->Describe();
        banner.pop_back();  // Describe() ends every line, the sink ends the message
        Log(banner);
    }
    m_input = std::move(input);
}

void ExporterSession::Send(const PendingCommand& command, const std::string& source) {
    if (!Running()) {
        LogError(source + ": " + DescribeCommand(command) + ", but the exporter is not running.");
        return;
    }

    const uint8_t seq = m_command_seq++;
    uint8_t pkt_buf[TELEMETRY_MAX_FRAME_SIZE];
    size_t pkt_len = 0;
    if (!BuildSystemCommandPacket(command.cmd, seq, command.args.data(), static_cast<uint8_t>(command.args.size()),
                                  pkt_buf, &pkt_len)) {
        LogError(source + ": could not build " + DescribeCommand(command));
        return;
    }

    if (!m_serial && !m_recorder) {
        Log(source + ": " + DescribeCommand(command) + ", but there is no --port to send it to.");
        return;
    }

    /* A lost port is skipped but the recording still gets every copy, so a
     * replay shows what was asked for. The command is not queued for later:
     * a screen switch that lands seconds late is worse than none. */
    const bool to_serial = m_serial && !m_serial_lost;
    for (int i = 0; i < kCommandRepeats; i++) {
        if (to_serial) m_serial->write(pkt_buf, pkt_len);
        if (m_recorder) m_recorder->write(pkt_buf, pkt_len);
    }
    if (to_serial) {
        CheckSerial();
    }

    const std::string what = DescribeCommand(command) + " (seq " + std::to_string(seq) + ")";
    if (m_serial && m_serial_lost) {
        LogError(source + ": " + what + " not sent: " + m_port + " is lost" + (m_recorder ? "; recorded only." : "."));
    } else {
        Log(source + ": sent " + what);
    }
}

void ExporterSession::CheckSerial() {
    if (!m_serial || m_serial_lost || m_serial->isOpen()) {
        return;
    }
    m_serial_lost = true;
    m_ticks_until_reopen = kSerialReopenTicks;
    LogError("Lost serial port " + m_port + "; retrying every second.");
}

void ExporterSession::RetrySerial() {
    if (!m_serial_lost || --m_ticks_until_reopen > 0) {
        return;
    }
    if (m_serial->reopen()) {
        m_serial_lost = false;
        Log("Serial port " + m_port + " reopened.");
        /* A car change while the port was lost was never delivered, and the
         * dash may have rebooted: send the car's skin again on the next frame. */
        m_car_skins->Reset();
        /* The dash may be another one, or run another firmware now. */
        AskDashInfo();
    } else {
        m_ticks_until_reopen = kSerialReopenTicks;
    }
}

void ExporterSession::AskDashInfo() {
    m_dash_reader.Reset();  // a partial line or frame from before is gone
    m_dash_info.OnPortOpened();
    Send(MakeGetInfo(), "dash info");
}

void ExporterSession::PollDash() {
    if (!m_serial || m_serial_lost) {
        return;
    }

    uint8_t buf[kDashReadChunk];
    for (int i = 0; i < kDashReadsPerTick; i++) {
        const size_t n = m_serial->read(buf, sizeof(buf));
        if (n == 0) {
            break;
        }
        for (const DashStreamEvent& event : m_dash_reader.Feed(buf, n)) {
            if (const auto* line = std::get_if<DashLogLine>(&event)) {
                m_log(LogLevel::kDash, "dash: " + line->text);
                continue;
            }
            const DashFrame& frame = std::get<DashFrame>(event);
            if (frame.type != TELEM_PKT_DEVICE_INFO) {
                continue;  // a type from a newer dash; nothing to do with it here
            }
            const auto info = ParseDeviceInfo(frame.payload.data(), frame.payload.size());
            if (!info) {
                LogError("dash: DEVICE_INFO too short (" + std::to_string(frame.payload.size()) + " bytes), ignored.");
            } else if (const auto message = m_dash_info.OnDeviceInfo(*info)) {
                Log(*message);
            }
        }
    }
    CheckSerial();  // a failed read closes the port, like a failed write

    if (const auto message = m_dash_info.Tick()) {
        Log(*message);
    }
}

bool ExporterSession::Tick() {
    if (!Running()) {
        return false;
    }

    RetrySerial();
    PollDash();

    /* Before the telemetry cycle, and whether or not a game is running, so the
     * screen can be switched with no sim open. */
    for (const TriggeredCommand& triggered : m_input->Poll()) {
        Send(triggered.command, triggered.source);
    }

    /* A failed cycle does not end the session. Leaving the car for the garage,
     * pausing, or sitting in the menus all make Poll() return false
     * legitimately, and stopping there would end a recording mid-session. */
    const bool got_frame = m_telemetry->Tick();
    CheckSerial();  // TelemetryPump stops writing once the port has closed

    if (got_frame) {
        /* Only after a frame: before the first one there is no car to read. */
        if (const auto skin = m_car_skins->Observe(m_game->Key(), m_telemetry->Latest().car_id)) {
            Send(*skin, "car skin");
        }
        m_frames++;
        if (m_reported_disconnect) {
            Log(std::string(m_game->Name()) + " telemetry resumed.");
            m_reported_disconnect = false;
        }
        m_consecutive_failures = 0;
    } else if (!m_reported_disconnect && ++m_consecutive_failures >= kDisconnectReportTicks) {
        Log(std::string("Waiting for ") + m_game->Name() + " telemetry...");
        m_reported_disconnect = true;
    }
    return got_frame;
}

SessionStatus ExporterSession::Status() const {
    SessionStatus status;
    if (!Running()) {
        return status;
    }
    status.running = true;
    status.game = m_game->Name();
    /* Same threshold as the "Waiting for ..." line, so a frame polled faster
     * than the sim produced it doesn't make the status flicker. */
    status.telemetry_live = m_frames > 0 && !m_reported_disconnect;
    status.frames = m_frames;
    status.serial = !m_serial ? SerialState::kOff : m_serial_lost ? SerialState::kLost : SerialState::kOpen;
    status.port = m_port;
    status.recording = m_recorder != nullptr;
    status.dash = m_dash_info.Status();
    status.latest = m_telemetry->Latest();
    return status;
}
