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
    m_status = SessionStatus{};
}

void SessionRunner::Enqueue(PendingCommand command, std::string source) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_status.running) {
        return;
    }
    m_commands.push_back({std::move(command), std::move(source)});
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
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            commands = std::exchange(m_commands, {});
            bindings = std::exchange(m_bindings, std::nullopt);
        }

        // The session is used unlocked: only this thread touches it now.
        if (bindings) {
            m_session.SetBindings(*bindings);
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
