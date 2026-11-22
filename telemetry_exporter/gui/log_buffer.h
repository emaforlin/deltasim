/**
 * @file log_buffer.h
 * @brief The GUI's log pane, fed by the session's LogSink (#56).
 *
 * The session logs from SessionRunner's worker thread; the GUI reads on its
 * own. LogBuffer is the hand-over: a bounded, locked list of lines, each with
 * a sequence number so the GUI copies only what it hasn't seen yet instead of
 * every line every frame.
 *
 * Platform-free; tested in tests/exporter/test_log_buffer.cpp.
 */

#ifndef LOG_BUFFER_H
#define LOG_BUFFER_H

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "common/log_sink.h"

/* Lines kept for the pane. Older ones are dropped. */
constexpr size_t kLogBufferLines = 500;

struct LogLine {
    uint64_t seq;  // 1 for the first line ever added, then +1; never reused
    LogLevel level;
    std::chrono::system_clock::time_point time;
    std::string text;  // one line, no newline
};

class LogBuffer {
 public:
    explicit LogBuffer(size_t capacity = kLogBufferLines) : m_capacity(capacity) {}
    LogBuffer(const LogBuffer&) = delete;
    LogBuffer& operator=(const LogBuffer&) = delete;

    /** @brief Add a message; one with several lines becomes several lines. A LogLevel::kDash
     *         message (the dash's own log, #122) is dropped. Thread-safe. */
    void Add(LogLevel level, const std::string& message);

    /** @brief A sink that adds to this buffer. The buffer must outlive whoever holds it. */
    LogSink Sink() {
        return [this](LogLevel level, const std::string& message) { Add(level, message); };
    }

    /** @brief The retained lines with seq > `after`, oldest first. Thread-safe. */
    std::vector<LogLine> Since(uint64_t after) const;

    /** @brief Seq of the newest line ever added; 0 before the first. */
    uint64_t LastSeq() const;

 private:
    const size_t m_capacity;
    mutable std::mutex m_mutex;
    std::deque<LogLine> m_lines;
    uint64_t m_last_seq = 0;
};

#endif /* LOG_BUFFER_H */
