#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "command_resequencer.h"
#include "common/log_sink.h"
#include "telemetry_protocol.h"

/**
 * Plays a .trec recording back on a schedule (#70): each entry is due
 * TIMESTAMP_MS after the start of its pass. The caller owns the clock and
 * passes the elapsed time in, so the host tests drive it with plain numbers.
 * System commands come out re-sequenced (CommandResequencer); REBOOT is
 * dropped. Not thread-safe.
 */
class TrecPlayer {
   public:
    using Packet = std::vector<uint8_t>;

    explicit TrecPlayer(LogSink log);
    ~TrecPlayer();

    /**
     * Check the header and read the file once for the entry count and duration.
     * Fails (with `*error` set) on a missing file, a bad header, or no
     * playable entry. A file that is corrupt or truncated part-way plays the
     * entries before the damage, with a warning logged here.
     */
    bool Open(const std::string& path, bool loop, std::string* error);

    /**
     * Append to `out` every entry due by `elapsed` (since the first Due call
     * of the replay), in file order. `next_seq` is the session's command
     * counter. At the end of the file it rewinds if looping, else Finished().
     * One call never returns entries from two passes.
     */
    void Due(std::chrono::milliseconds elapsed, uint8_t& next_seq, std::vector<Packet>& out);

    bool Finished() const { return m_finished; }
    std::chrono::milliseconds Position() const { return m_position; }  // into the current pass, 0..Duration()
    std::chrono::milliseconds Duration() const { return m_duration; }  // largest TIMESTAMP_MS
    size_t Entries() const { return m_entries; }                       // playable entries per pass
    uint32_t Pass() const { return m_pass; }                           // 1-based
    uint64_t Sent() const { return m_sent; }                           // packets returned so far, all passes

   private:
    struct FileCloser {
        void operator()(FILE* f) const {
            if (f) std::fclose(f);
        }
    };

    /**
     * Read the next entry into m_next; false once this pass's m_entries are
     * read. A read that fails before then logs it and finishes the replay,
     * looping or not.
     */
    bool ReadNext();
    /** Rewind for the next pass (loop) or finish. */
    void EndOfPass(std::chrono::milliseconds elapsed);
    /** Stop for good and log the summary: `complete` when the last pass reached its end. */
    void Finish(bool complete);
    void LogCommand(const CommandResequencer::Result& result);

    std::unique_ptr<FILE, FileCloser> m_file;
    LogSink m_log;
    CommandResequencer m_resequencer;
    bool m_loop = false;

    size_t m_entries = 0;  // playable entries, from Open()'s pass
    std::chrono::milliseconds m_duration{0};

    size_t m_index = 0;        // entries read this pass
    bool m_have_next = false;  // one entry read ahead
    uint32_t m_next_ts = 0;
    uint8_t m_next[TELEMETRY_MAX_FRAME_SIZE] = {};
    uint16_t m_next_len = 0;

    std::chrono::milliseconds m_pass_start{0};  // `elapsed` at which this pass began
    std::chrono::milliseconds m_position{0};
    uint32_t m_pass = 1;
    uint64_t m_sent = 0;
    bool m_finished = false;
    std::string m_name;  // file name, for log lines
};
