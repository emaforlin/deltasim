#include "command_resequencer.h"

#include "telemetry_protocol.h"

CommandResequencer::Result CommandResequencer::Rewrite(uint8_t* frame, size_t len, uint8_t& next_seq) {
    if (len < TELEMETRY_HEADER_SIZE + TELEM_CMD_HEADER_SIZE + TELEMETRY_CRC_SIZE || len > TELEMETRY_MAX_FRAME_SIZE) {
        return {};
    }

    if (frame[0] != TELEMETRY_START_BYTE_1 || frame[1] != TELEMETRY_START_BYTE_2 || frame[2] != TELEM_PKT_SYSTEM) {
        return {};
    }

    const uint8_t payload_len = frame[3];
    if (payload_len != len - TELEMETRY_HEADER_SIZE - TELEMETRY_CRC_SIZE || payload_len < TELEM_CMD_HEADER_SIZE) {
        return {};
    }

    const uint8_t crc_len = static_cast<uint8_t>(payload_len + 2);  // TYPE + LEN + PAYLOAD
    if (telemetry_crc8(&frame[2], crc_len) != frame[len - 1]) {
        return {};
    }

    Result result;
    result.is_command = true;
    result.command = frame[4];
    result.old_seq = frame[5];

    if (m_have_last && result.command == m_last_command && result.old_seq == m_last_old_seq) {
        result.new_seq = m_last_new_seq;
        result.first_copy = false;
    } else {
        result.new_seq = next_seq++;
        result.first_copy = true;
        m_have_last = true;
        m_last_command = result.command;
        m_last_old_seq = result.old_seq;
        m_last_new_seq = result.new_seq;
    }

    if (result.command == SYS_CMD_REBOOT) {
        result.action = Action::kSkip;
        return result;
    }

    frame[5] = result.new_seq;
    frame[len - 1] = telemetry_crc8(&frame[2], crc_len);
    return result;
}

void CommandResequencer::Reset() { m_have_last = false; }
