#pragma once

#include <cstddef>
#include <cstdint>

/**
 * Gives the system commands in a recording fresh SEQs as they are replayed
 * (#70). The dash drops a (COMMAND, SEQ) pair it has seen recently, so a
 * recorded command replayed with its old SEQ is dropped on a loop's second pass.
 */
class CommandResequencer {
   public:
    enum class Action {
        kSend,  // send the frame (possibly rewritten)
        kSkip,  // REBOOT: don't send
    };
    struct Result {
        Action action = Action::kSend;
        bool is_command = false;  // a valid TELEM_PKT_SYSTEM frame
        bool first_copy = false;  // the first of its back-to-back copies: log it once
        uint8_t command = 0;
        uint8_t old_seq = 0, new_seq = 0;
    };

    /**
     * Rewrites `frame` in place when it is a valid system command: SEQ from
     * `next_seq` (bumped once per command, not per copy), CRC recomputed.
     * Anything else (telemetry, a malformed frame, a bad CRC) is left byte-identical.
     */
    Result Rewrite(uint8_t* frame, size_t len, uint8_t& next_seq);

    /** Forget the last command: call at every rewind, so a loop's next pass gets fresh SEQs */
    void Reset();

   private:
    bool m_have_last = false;
    uint8_t m_last_command = 0, m_last_old_seq = 0, m_last_new_seq = 0;
};
