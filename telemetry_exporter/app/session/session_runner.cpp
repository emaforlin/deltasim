#include "session_runner.h"

#include <utility>

SessionRunner::SessionRunner(LogSink log) : m_session(std::move(log)) {}

SessionRunner::~SessionRunner() { Stop(); }

bool SessionRunner::Start(const ExporterConfig& config) {
    Stop();

    // The worker isn't running, so this thread may touch the session.
    if (!m_session.Start(config)) {
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_commands.clear();
        m_bindings.reset();
        m_firmware_update.reset();
        m_cancel_update = false;
        m_status = m_session.Status();
    }
    m_worker = std::jthread([this](std::stop_token stop) { Run(stop); });
    return true;
}

void SessionRunner::Stop() {
    if (m_worker.joinable()) {
        m_worker.request_stop();
        m_worker.join();
    }
    m_session.Stop();

    std::lock_guard<std::mutex> lock(m_mutex);
    m_commands.clear();
    m_bindings.reset();
    m_firmware_update.reset();
    m_cancel_update = false;
    m_status = SessionStatus{};
}

void SessionRunner::Enqueue(PendingCommand command, std::string source) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_status.running) {
        return;
    }
    m_commands.push_back({std::move(command), std::move(source)});
}

bool SessionRunner::CommandsQueued() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return !m_commands.empty();
}

void SessionRunner::EnqueueFirmwareUpdate(std::vector<uint8_t> image, std::string label) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_status.running) {
        return;
    }
    m_firmware_update.emplace(std::move(image), std::move(label));
}

void SessionRunner::CancelFirmwareUpdate() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_status.running) {
        m_cancel_update = true;
    }
}

void SessionRunner::SetBindings(const ScreenBindings& bindings) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_bindings = bindings;
}

SessionStatus SessionRunner::Status() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_status;
}

void SessionRunner::Run(std::stop_token stop) {
    while (!stop.stop_requested()) {
        std::deque<TriggeredCommand> commands;
        std::optional<ScreenBindings> bindings;
        std::optional<std::pair<std::vector<uint8_t>, std::string>> firmware_update;
        bool cancel_update = false;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            commands = std::exchange(m_commands, {});
            bindings = std::exchange(m_bindings, std::nullopt);
            firmware_update = std::exchange(m_firmware_update, std::nullopt);
            cancel_update = std::exchange(m_cancel_update, false);
        }

        // The session is used unlocked: only this thread touches it now.
        if (bindings) {
            m_session.SetBindings(*bindings);
        }
        if (firmware_update) {
            m_session.UpdateFirmwareImage(std::move(firmware_update->first), firmware_update->second);
        }
        if (cancel_update) {
            m_session.CancelFirmwareUpdate();
        }
        for (const TriggeredCommand& queued : commands) {
            m_session.Send(queued.command, queued.source);
        }
        m_session.Tick();

        SessionStatus status = m_session.Status();
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_status = std::move(status);
        }

        std::this_thread::sleep_for(kSessionTickInterval);
    }
}
