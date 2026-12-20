/**
 * @file dash_stream_reader.h
 * @brief Splits what the dash sends on its serial port into frames and log lines (#122).
 *
 * The dash's UART0 carries its ESP_LOG text and, between two lines, the frames it
 * sends to the host (types >= TELEM_PKT_DASH_TO_HOST_MIN, see telemetry_protocol.h).
 * The firmware writes both through one mutex, so a frame always starts at a line
 * boundary: the reader only looks for 0xAA 0x55 there, and a log line that happens
 * to contain those bytes stays text.
 *
 * At a line boundary, a candidate whose TYPE is below 0x20 or whose LENGTH is over
 * TELEMETRY_MAX_PAYLOAD was text after all and goes back to the line. One whose CRC
 * does not match is dropped whole and counted (crc_errors()); the reader is then
 * back at a boundary, ready for the next frame.
 *
 * Platform-free; tested in tests/exporter/test_dash_stream_reader.cpp.
 */

#ifndef DASH_STREAM_READER_H
#define DASH_STREAM_READER_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

/* A longer log line is emitted in pieces of this many bytes. */
constexpr size_t kDashLogLineMax = 512;

struct DashFrame {
    uint8_t type;
    std::vector<uint8_t> payload;  // CRC checked
};

struct DashLogLine {
    std::string text;  // one line, without its "\r\n" / "\n"; never empty
};

using DashStreamEvent = std::variant<DashFrame, DashLogLine>;

class DashStreamReader {
 public:
    /** @brief Consume @p len bytes; returns the frames and complete lines they finish, in order. */
    std::vector<DashStreamEvent> Feed(const uint8_t* data, size_t len);

    /** @brief Forget a partial frame or line, for a port that was just (re)opened. */
    void Reset();

    /** @brief Frames dropped for a CRC mismatch since construction. */
    uint32_t crc_errors() const { return m_crc_errors; }

 private:
    enum class State { kText, kStart2, kType, kLength, kPayload, kCrc };

    void Byte(uint8_t b, std::vector<DashStreamEvent>& out);
    void TextByte(uint8_t b, std::vector<DashStreamEvent>& out);
    void NotAFrame(uint8_t b, std::vector<DashStreamEvent>& out);
    void EndLine(std::vector<DashStreamEvent>& out);

    State m_state = State::kText;
    std::string m_line;
    std::vector<uint8_t> m_frame;  // the candidate frame's bytes so far, from 0xAA
    uint8_t m_length = 0;
    uint32_t m_crc_errors = 0;
};

/**
 * @brief The text to log for a line: the line, or "<n bytes that are not text>" when it has a
 *        control character or invalid UTF-8. A byte lost on the wire can make the rest of a
 *        frame look like a line, and a DEVICE_CERT's bytes must never reach the log (#181).
 *        Tab, CR and ESC (the log's colours) are not control characters here.
 */
std::string DashLineForLog(const std::string& line);

#endif /* DASH_STREAM_READER_H */
