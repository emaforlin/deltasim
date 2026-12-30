#include "ipc_main.h"

#include <fcntl.h>
#include <io.h>
#include <process.h>

#include <chrono>
#include <cstdio>
#include <iostream>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

#include "app/platform/devices.h"
#include "app/platform/http_client_win.h"
#include "app/session/session_runner.h"
#include "app/update/firmware_manifest.h"
#include "app/update/release_key.h"
#include "app/update/update_args.h"
#include "gui/log_buffer.h"
#include "ipc_server.h"

namespace {

/**
 * Keep the real stdout for the protocol and point file descriptor 1 at stderr, so
 * that nothing else can write between the lines. @return the copy, or -1.
 */
int TakeStdout() {
    _setmode(0, _O_BINARY);
    const int out = _dup(1);
    if (out == -1) return -1;
    _setmode(out, _O_BINARY);
    if (_dup2(2, 1) != 0) {  // there is no stderr
        static_cast<void>(std::freopen("NUL", "w", stdout));
    }
    return out;
}

/* What the reader thread has read and the main one has not taken. */
struct Input {
    std::mutex mutex;
    std::string bytes;
    bool closed = false;
};

/* Detached: it spends its life blocked in _read(), which nothing can interrupt.
 * _read() and not std::cin or fread(), which wait for a full buffer. */
void ReadStdin(std::shared_ptr<Input> input) {
    std::thread([input] {
        char buffer[4096];
        for (;;) {
            const int n = _read(0, buffer, sizeof(buffer));
            std::lock_guard<std::mutex> lock(input->mutex);
            if (n <= 0) {
                input->closed = true;
                return;
            }
            input->bytes.append(buffer, static_cast<size_t>(n));
        }
    }).detach();
}

class SessionBackend final : public IpcBackend {
 public:
    explicit SessionBackend(SessionRunner& runner) : m_runner(runner) {}

    bool Start(const ExporterConfig& config) override { return m_runner.Start(config); }
    void Stop() override { m_runner.Stop(); }
    SessionStatus Status() const override { return m_runner.Status(); }
    void Send(PendingCommand command) override { m_runner.Enqueue(std::move(command), "ipc"); }
    bool CommandsQueued() const override { return m_runner.CommandsQueued(); }
    void SetBindings(const ScreenBindings& bindings) override { m_runner.SetBindings(bindings); }
    void UpdateFirmware(std::vector<uint8_t> image, std::string label) override {
        m_runner.EnqueueFirmwareUpdate(std::move(image), std::move(label));
    }
    void CancelFirmwareUpdate() override { m_runner.CancelFirmwareUpdate(); }
    std::vector<ComPortInfo> SerialPorts() override { return ::ListComPorts(); }
    std::vector<JoystickInfo> Joysticks() override { return ::ListJoysticks(); }
    void StartCapture(CaptureTarget target) override {
        CancelCapture();
        if (target == CaptureTarget::kKey) {
            m_key.Start();
        } else {
            m_button.Start();
        }
    }
    void CancelCapture() override {
        m_key.Cancel();
        m_button.Cancel();
    }
    std::optional<int> PollKey() override { return m_key.Poll(); }
    std::optional<CapturedButton> PollButton() override { return m_button.Poll(); }

 private:
    SessionRunner& m_runner;
    KeyCapture m_key;
    ButtonCapture m_button;
};

}  // namespace

int RunIpc(const std::vector<std::string>& args) {
    const int out = TakeStdout();
    if (out == -1) {
        std::cerr << "--ipc: could not duplicate stdout." << std::endl;
        return 1;
    }

    LogBuffer log;  // before everything that logs into it
    SessionRunner runner(log.Sink());
    SessionBackend backend(runner);

    const UpdateArgs update_args = ParseUpdateArgs(args);
    for (const std::string& warning : update_args.warnings) {
        log.Add(LogLevel::kError, warning);
    }
    const std::string base = update_args.base_url.value_or(kDefaultUpdateBaseUrl);
    if (update_args.base_url) {
        log.Add(LogLevel::kInfo, "Firmware check: using " + base + " (--update-url).");
    }

    IpcServer::Options options;
    options.config_path = DefaultConfigPath();
    options.make_updater = [&log, base] {
        return std::make_unique<FirmwareUpdater>(MakeWinHttpClient(), base, kReleaseKeyPem, log.Sink());
    };
    options.clock = [] {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch());
    };
    /* After a failed write the parent is gone, but a transfer still has to finish. */
    options.write_line = [out, failed = false](const std::string& line) mutable {
        const std::string text = line + '\n';
        for (size_t done = 0; !failed && done < text.size();) {
            const int n = _write(out, text.data() + done, static_cast<unsigned int>(text.size() - done));
            if (n <= 0) {
                failed = true;
            } else {
                done += static_cast<size_t>(n);
            }
        }
    };

    IpcServer server(backend, log, std::move(options));
    server.Begin();

    const auto input = std::make_shared<Input>();
    ReadStdin(input);
    for (;;) {
        std::string bytes;
        bool closed = false;
        {
            std::lock_guard<std::mutex> lock(input->mutex);
            bytes.swap(input->bytes);
            closed = input->closed;
        }
        server.OnInput(bytes);
        if (closed) server.OnInputClosed();
        if (!server.Tick()) break;
        std::this_thread::sleep_for(kSessionTickInterval);
    }

    /* Not a return: the reader is still in _read(), and a normal exit can wait for
     * it, or for a pending HTTP request. */
    runner.Stop();
    _exit(0);  // not std::_Exit(): the msvcrt MinGW the CI uses does not link it
}
