#include "trec_player.h"

#include <algorithm>
#include <filesystem>
#include <utility>

#include "trec_format.h"

namespace {

void Emit(const LogSink& log, LogLevel level, const std::string& message) {
    if (log) log(level, message);
}

std::string Seconds(std::chrono::milliseconds ms) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f s", static_cast<double>(ms.count()) / 1000.0);
    return buf;
}

}  // namespace

TrecPlayer::TrecPlayer(LogSink log) : m_log(std::move(log)) {}

TrecPlayer::~TrecPlayer() = default;

bool TrecPlayer::Open(const std::string& path, bool loop, std::string* error) {
    // A second Open() starts from scratch.
    m_resequencer.Reset();
    m_loop = false;
    m_entries = 0;
    m_duration = std::chrono::milliseconds{0};
    m_index = 0;
    m_have_next = false;
    m_pass_start = std::chrono::milliseconds{0};
    m_position = std::chrono::milliseconds{0};
    m_pass = 1;
    m_sent = 0;
    m_finished = false;
    m_name = std::filesystem::path(path).filename().string();

    m_file.reset(std::fopen(path.c_str(), "rb"));
    if (!m_file) {
        *error = "cannot open " + path;
        return false;
    }
    if (!trec_read_file_header(m_file.get())) {
        m_file.reset();
        *error = path + " is not a .trec recording (or not version 1)";
        return false;
    }

    // Pre-pass: count the playable entries and find the duration. m_next is
    // only scratch space here; playback reads the entries again.
    uint32_t ts = 0;
    uint16_t len = 0;
    trec_read_result_t result;
    while ((result = trec_read_entry(m_file.get(), &ts, m_next, sizeof(m_next), &len)) == TREC_READ_OK) {
        m_entries++;
        m_duration = std::max(m_duration, std::chrono::milliseconds{ts});
    }

    const std::string n = std::to_string(m_entries);
    switch (result) {
        case TREC_READ_CORRUPT:
            Emit(m_log, LogLevel::kError,
                 m_name + ": corrupt or truncated at packet " + n + "; replaying the " + n + " packets before it.");
            break;
        case TREC_READ_TOO_LONG:
            Emit(m_log, LogLevel::kError,
                 m_name + ": packet " + n + " is " + std::to_string(len) +
                     " bytes, larger than any telemetry packet (" + std::to_string(TELEMETRY_MAX_FRAME_SIZE) +
                     "); replaying the " + n + " packets before it.");
            break;
        case TREC_READ_OK:
        case TREC_READ_END:
            break;
    }

    // Without this check a header-only file with loop on would rewind on every tick.
    if (m_entries == 0) {
        m_file.reset();
        *error = path + " has no packets to replay";
        return false;
    }

    if (std::fseek(m_file.get(), TREC_FILE_HEADER_SIZE, SEEK_SET) != 0) {
        m_file.reset();
        *error = "cannot rewind " + path;
        return false;
    }

    m_loop = loop;

    return true;
}

void TrecPlayer::Due(std::chrono::milliseconds elapsed, uint8_t& next_seq, std::vector<Packet>& out) {
    if (m_finished) return;
    const auto into_pass = elapsed - m_pass_start;
    m_position = std::clamp(into_pass, std::chrono::milliseconds{0}, m_duration);

    while (true) {
        if (!m_have_next && !(m_have_next = ReadNext())) {
            if (!m_finished) EndOfPass(elapsed);  // a read error has already finished the replay
            return;                               // never two passes in one call
        }
        // Due from the start of the pass, not from summed sleeps: no drift. A
        // timestamp that goes backwards is already due and goes out at once.
        if (std::chrono::milliseconds{m_next_ts} > into_pass) return;

        m_have_next = false;
        m_index++;
        const auto result = m_resequencer.Rewrite(m_next, m_next_len, next_seq);
        if (result.is_command && result.first_copy) LogCommand(result);
        if (result.action == CommandResequencer::Action::kSkip) continue;
        out.emplace_back(m_next, m_next + m_next_len);
        m_sent++;
    }
}

bool TrecPlayer::ReadNext() {
    // Stop at the count Open() found, so playback never reads into a damaged tail.
    if (m_index == m_entries) return false;
    if (trec_read_entry(m_file.get(), &m_next_ts, m_next, sizeof(m_next), &m_next_len) == TREC_READ_OK) return true;

    // Open() read this far cleanly, so the file changed since (another writer
    // truncated or rewrote it) or the read failed. Looping would spin on it.
    Emit(m_log, LogLevel::kError,
         m_name + ": packet " + std::to_string(m_index) +
             " can't be read any more; the file changed since it was opened, or the read failed. Stopping the replay.");
    Finish(false);
    return false;
}

void TrecPlayer::EndOfPass(std::chrono::milliseconds elapsed) {
    if (m_loop && std::fseek(m_file.get(), TREC_FILE_HEADER_SIZE, SEEK_SET) == 0) {
        m_index = 0;
        // The next pass starts now, so a stall doesn't cause a catch-up burst.
        m_pass_start = elapsed;
        m_position = std::chrono::milliseconds{0};
        m_pass++;
        // A loop's next pass gets fresh SEQs, or the dash drops its commands as duplicates.
        m_resequencer.Reset();
        Emit(m_log, LogLevel::kInfo, "Replay pass " + std::to_string(m_pass) + ".");
        return;
    }
    if (m_loop) {
        Emit(m_log, LogLevel::kError, m_name + ": cannot rewind; stopping the replay.");
        Finish(false);
        return;
    }
    m_position = m_duration;
    Finish(true);
}

void TrecPlayer::Finish(bool complete) {
    m_finished = true;
    if (complete) {
        Emit(m_log, LogLevel::kInfo,
             "Replay finished: " + std::to_string(m_sent) + " packets, " + Seconds(m_duration) + ".");
    } else {
        Emit(m_log, LogLevel::kInfo,
             "Replay stopped: " + std::to_string(m_sent) + " packets, at " + Seconds(m_position) + " of " +
                 Seconds(m_duration) + ".");
    }
}

void TrecPlayer::LogCommand(const CommandResequencer::Result& result) {
    char buf[64];
    if (result.action == CommandResequencer::Action::kSkip) {
        std::snprintf(buf, sizeof(buf), "replay: skipped REBOOT");
    } else {
        std::snprintf(buf, sizeof(buf), "replay: command 0x%02X (seq %u -> %u)", result.command,
                      static_cast<unsigned>(result.old_seq), static_cast<unsigned>(result.new_seq));
    }
    Emit(m_log, LogLevel::kInfo, buf);
}