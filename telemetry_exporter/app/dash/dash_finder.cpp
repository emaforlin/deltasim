#include "dash_finder.h"

#include <utility>
#include <variant>

#include "io/packer/telemetry_packer.h"

namespace {

/* As the session's commands: there is no ACK, and the dash drops the repeats. */
constexpr int kCommandRepeats = 3;
constexpr size_t kReadChunk = 256;
constexpr int kReadsPerTick = 8;  // bounds a device that never stops sending

std::string Join(const std::vector<std::string>& names) {
    std::string out;
    for (const std::string& name : names) out += (out.empty() ? "" : ", ") + name;
    return out;
}

}  // namespace

DashFinder::DashFinder(DashProbePorts& ports, std::function<uint8_t()> next_seq, LogSink log)
    : m_ports(ports), m_next_seq(std::move(next_seq)), m_log(std::move(log)) {}

void DashFinder::Start(Ms now) {
    m_ports.Close();
    m_searching = true;
    m_in_round = false;
    m_next_round = now;
    m_current.clear();
    m_reported.clear();
}

std::optional<FoundDash> DashFinder::Tick(Ms now) {
    if (!m_searching) return std::nullopt;
    if (!m_in_round) {
        if (now < m_next_round) return std::nullopt;
        StartRound();
    }
    if (m_current.empty()) {
        if (m_queue.empty()) {
            EndRound(now);
        } else {
            OpenNext(now);
        }
        return std::nullopt;
    }
    if (const auto info = ReadAnswer()) {
        m_searching = false;
        m_last_port = std::exchange(m_current, {});
        return FoundDash{m_last_port, *info};
    }
    if (!m_ports.IsOpen() || now >= m_deadline) {
        m_ports.Close();
        m_silent.push_back(std::exchange(m_current, {}));
    }
    return std::nullopt;
}

void DashFinder::StartRound() {
    m_in_round = true;
    m_queue.clear();
    m_silent.clear();
    m_unopened.clear();
    for (const ComPortInfo& info : m_ports.List()) {
        if (info.bluetooth) continue;
        if (info.port == m_last_port) {
            m_queue.push_front(info.port);
        } else {
            m_queue.push_back(info.port);
        }
    }
}

void DashFinder::OpenNext(Ms now) {
    const std::string port = m_queue.front();
    m_queue.pop_front();

    uint8_t frame[TELEMETRY_MAX_FRAME_SIZE];
    size_t len = 0;
    bool sent = m_ports.Open(port) && BuildSystemCommandPacket(SYS_CMD_GET_INFO, m_next_seq(), nullptr, 0, frame, &len);
    for (int i = 0; sent && i < kCommandRepeats; i++) sent = m_ports.Write(frame, len);
    if (!sent) {
        m_ports.Close();
        m_unopened.push_back(port);
        return;
    }
    m_reader.Reset();
    m_current = port;
    m_deadline = now + kDashProbeWindow;
}

std::optional<DashDeviceInfo> DashFinder::ReadAnswer() {
    uint8_t buf[kReadChunk];
    for (int i = 0; i < kReadsPerTick; i++) {
        const size_t n = m_ports.Read(buf, sizeof(buf));
        if (n == 0) break;
        for (const DashStreamEvent& event : m_reader.Feed(buf, n)) {
            const auto* frame = std::get_if<DashFrame>(&event);
            if (!frame || frame->type != TELEM_PKT_DEVICE_INFO) continue;
            if (const auto info = ParseDeviceInfo(frame->payload.data(), frame->payload.size())) return info;
        }
    }
    return std::nullopt;
}

void DashFinder::EndRound(Ms now) {
    m_in_round = false;
    m_next_round = now + kDashProbeEvery;

    std::string what;
    if (!m_silent.empty()) what = "no answer on " + Join(m_silent);
    if (!m_unopened.empty()) what += (what.empty() ? "" : "; ") + ("could not use " + Join(m_unopened));
    if (what.empty()) what = "there is no serial port to try";
    if (what == m_reported) return;  // once, not every round
    m_reported = what;
    m_log(LogLevel::kError, "No dash found: " + what + ". Looking again every second. A dash with firmware older " +
                                "than 1.0 does not answer: choose its port by hand.");
}
