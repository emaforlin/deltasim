/**
 * @file session_runner.h
 * @brief Runs an ExporterSession on its own thread, for the GUI (#56).
 *
 * The GUI's render loop slows down or stops when the window is in the
 * background, which is where it sits while racing, so the telemetry cannot be
 * paced by it. The worker ticks the session every kSessionTickInterval; the
 * GUI thread only queues commands and reads status copies.
 *
 * Start(), Stop() and Running() belong to one thread (the GUI's). Enqueue(),
 * CommandsQueued(), SetBindings() and Status() may be called from any thread. The log sink is
 * called from the worker thread as well as from the caller of Start()/Stop().
 */

#ifndef SESSION_RUNNER_H
#define SESSION_RUNNER_H

#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "exporter_session.h"
#include "app/input/input_bindings.h"

class SessionRunner {
 public:
    explicit SessionRunner(LogSink log);
    ~SessionRunner();
    SessionRunner(const SessionRunner&) = delete;
    SessionRunner& operator=(const SessionRunner&) = delete;

    /**
     * @brief Start the session on the calling thread, then hand it to the worker.
     * @return false if ExporterSession::Start() failed; nothing is left running.
     */
    bool Start(const ExporterConfig& config);

    /** @brief Stop the worker and close the session. Safe to call when stopped. */
    void Stop();

    bool Running() const { return m_worker.joinable(); }

    /** @brief Send `command` on the worker's next tick. Dropped when stopped. */
    void Enqueue(PendingCommand command, std::string source);

    /** @brief The worker has not taken every queued command yet. Once it has, Stop() lets it send them. */
    bool CommandsQueued() const;

    /** @brief Start update-fw with `image` on the worker's next tick, before the queued commands. Dropped when stopped;
     *         replaces one not yet started. */
    void EnqueueFirmwareUpdate(std::vector<uint8_t> image, std::string label);

    /** @brief End the transfer on the worker's next tick; nothing if none runs. */
    void CancelFirmwareUpdate();

    /** @brief Replace the screen bindings on the worker's next tick. */
    void SetBindings(const ScreenBindings& bindings);

    /** @brief The status as of the last tick. */
    SessionStatus Status() const;

 private:
    void Run(std::stop_token stop);

    ExporterSession m_session;  // owned by the worker while it runs

    mutable std::mutex m_mutex;  // guards everything below
    std::deque<TriggeredCommand> m_commands;
    std::optional<ScreenBindings> m_bindings;
    std::optional<std::pair<std::vector<uint8_t>, std::string>> m_firmware_update;  // image and label
    bool m_cancel_update = false;
    SessionStatus m_status;

    std::jthread m_worker;  // last, so it stops before the members it uses go away
};

#endif /* SESSION_RUNNER_H */
