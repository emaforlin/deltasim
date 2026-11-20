#include "log_buffer.h"

#include <algorithm>

void LogBuffer::Add(LogLevel level, const std::string& message) {
    // The dash's own log lines are for the CLI; the GUI's pane shows the exporter's.
    if (level == LogLevel::kDash) {
        return;
    }
    const auto now = std::chrono::system_clock::now();

    std::lock_guard<std::mutex> lock(m_mutex);
    size_t start = 0;
    while (true) {
        const size_t end = message.find('\n', start);
        std::string line = message.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        m_lines.push_back({++m_last_seq, level, now, std::move(line)});
        if (end == std::string::npos) break;
        start = end + 1;
    }
    while (m_lines.size() > m_capacity) {
        m_lines.pop_front();
    }
}

std::vector<LogLine> LogBuffer::Since(uint64_t after) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    // Seqs are consecutive within m_lines, so the first one wanted is found by arithmetic.
    std::vector<LogLine> lines;
    if (m_lines.empty() || after >= m_last_seq) {
        return lines;
    }
    const uint64_t first = m_lines.front().seq;
    const size_t skip = after < first ? 0 : static_cast<size_t>(after - first + 1);
    lines.assign(m_lines.begin() + static_cast<std::ptrdiff_t>(skip), m_lines.end());
    return lines;
}

uint64_t LogBuffer::LastSeq() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_last_seq;
}
