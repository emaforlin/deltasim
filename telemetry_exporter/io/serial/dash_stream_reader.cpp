#include "dash_stream_reader.h"

#include "telemetry_protocol.h"

std::vector<DashStreamEvent> DashStreamReader::Feed(const uint8_t* data, size_t len) {
    std::vector<DashStreamEvent> out;
    for (size_t i = 0; i < len; i++) {
        Byte(data[i], out);
    }
    return out;
}

void DashStreamReader::Reset() {
    m_state = State::kText;
    m_line.clear();
    m_frame.clear();
    m_length = 0;
}

void DashStreamReader::Byte(uint8_t b, std::vector<DashStreamEvent>& out) {
    switch (m_state) {
        case State::kText:
            if (m_line.empty() && b == TELEMETRY_START_BYTE_1) {
                m_frame.assign(1, b);
                m_state = State::kStart2;
            } else {
                TextByte(b, out);
            }
            return;

        case State::kStart2:
            if (b != TELEMETRY_START_BYTE_2) {
                NotAFrame(b, out);
                return;
            }
            m_frame.push_back(b);
            m_state = State::kType;
            return;

        case State::kType:
            if (b < TELEM_PKT_DASH_TO_HOST_MIN) {
                NotAFrame(b, out);
                return;
            }
            m_frame.push_back(b);
            m_state = State::kLength;
            return;

        case State::kLength:
            if (b > TELEMETRY_MAX_PAYLOAD) {
                NotAFrame(b, out);
                return;
            }
            m_frame.push_back(b);
            m_length = b;
            m_state = m_length == 0 ? State::kCrc : State::kPayload;
            return;

        case State::kPayload:
            m_frame.push_back(b);
            if (m_frame.size() == TELEMETRY_HEADER_SIZE + m_length) {
                m_state = State::kCrc;
            }
            return;

        case State::kCrc: {
            // CRC over TYPE + LENGTH + PAYLOAD, as the dash's consumer checks it.
            const uint8_t crc = telemetry_crc8(&m_frame[2], static_cast<uint8_t>(2 + m_length));
            if (crc == b) {
                out.push_back(DashFrame{m_frame[2], std::vector<uint8_t>(m_frame.begin() + TELEMETRY_HEADER_SIZE,
                                                                         m_frame.end())});
            } else {
                m_crc_errors++;
            }
            m_frame.clear();
            m_state = State::kText;
            return;
        }
    }
}

void DashStreamReader::TextByte(uint8_t b, std::vector<DashStreamEvent>& out) {
    if (b == '\n') {
        EndLine(out);
        return;
    }
    m_line.push_back(static_cast<char>(b));
    if (m_line.size() >= kDashLogLineMax) {
        EndLine(out);
    }
}

// The candidate was log text that started at a line boundary: its bytes, and the
// one that gave it away, go to the line. The line is no longer empty, so none of
// them can start another frame.
void DashStreamReader::NotAFrame(uint8_t b, std::vector<DashStreamEvent>& out) {
    std::vector<uint8_t> bytes;
    bytes.swap(m_frame);
    bytes.push_back(b);
    m_state = State::kText;
    for (uint8_t c : bytes) {
        TextByte(c, out);
    }
}

void DashStreamReader::EndLine(std::vector<DashStreamEvent>& out) {
    if (!m_line.empty() && m_line.back() == '\r') {
        m_line.pop_back();
    }
    if (!m_line.empty()) {
        out.push_back(DashLogLine{std::move(m_line)});
    }
    m_line.clear();
}

std::string DashLineForLog(const std::string& line) {
    bool text = true;
    for (size_t i = 0; i < line.size() && text; i++) {
        const uint8_t b = static_cast<uint8_t>(line[i]);
        if (b < 0x20) {
            text = b == '\t' || b == '\r' || b == 0x1B;
        } else if (b == 0x7F) {
            text = false;
        } else if (b >= 0x80) {
            size_t follow = 0;
            if (b >= 0xC2 && b <= 0xDF) {
                follow = 1;
            } else if (b >= 0xE0 && b <= 0xEF) {
                follow = 2;
            } else if (b >= 0xF0 && b <= 0xF4) {
                follow = 3;
            } else {
                text = false;
            }
            if (text && i + follow >= line.size()) {
                text = false;
            }
            for (size_t k = 1; text && k <= follow; k++) {
                text = (static_cast<uint8_t>(line[i + k]) & 0xC0) == 0x80;
            }
            i += follow;
        }
    }
    if (text) {
        return line;
    }
    return "<" + std::to_string(line.size()) + " bytes that are not text>";
}
