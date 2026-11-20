/**
 * @file log_sink.h
 * @brief Where the exporter's status lines go.
 *
 * The CLI prints them; the GUI (#56) shows them in its log pane. A message is
 * one or more lines without the trailing newline; the sink ends it. A sink can
 * be called from the thread that runs the session, so a GUI sink must lock.
 *
 * kDash is a line the dash itself logged on its serial port (#122), already
 * prefixed "dash: ". The CLI prints it with the rest; the GUI drops it.
 */

#ifndef LOG_SINK_H
#define LOG_SINK_H

#include <functional>
#include <iostream>
#include <string>

enum class LogLevel {
    kInfo,
    kError,
    kDash,  // the dash's own ESP_LOG output, relayed by the session
};

using LogSink = std::function<void(LogLevel level, const std::string& message)>;

/** @brief The CLI's sink: info and dash lines to stdout, errors to stderr, each message flushed. */
inline LogSink ConsoleLogSink() {
    return [](LogLevel level, const std::string& message) {
        std::ostream& out = (level == LogLevel::kError) ? std::cerr : std::cout;
        out << message << std::endl;
    };
}

#endif /* LOG_SINK_H */
