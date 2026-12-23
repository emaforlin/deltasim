#include "firmware_sender.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <utility>
#include <variant>

#include "xfer_sha256.h"

namespace {

constexpr uint32_t kBlock = TELEM_XFER_BLOCK_SIZE;
constexpr uint32_t kWindow = TELEM_XFER_WINDOW_BLOCKS * TELEM_XFER_BLOCK_SIZE;
constexpr uint32_t kDataMax = TELEM_XFER_DATA_MAX;
constexpr size_t kDataFrameMax = TELEMETRY_MAX_FRAME_SIZE;

/* Like Send() in the session: no ACK path for commands, so 3 copies with one seq. */
constexpr int kCommandRepeats = 3;

/* What the dash sends back is ACKs (13 bytes each) and a few log lines: one or two
 * reads is the usual case, the cap only bounds a backlog. */
constexpr size_t kReadChunk = 256;
constexpr int kReadsPerTick = 64;

/* ESP_ERR_OTA_ROLLBACK_INVALID_STATE (esp_ota_ops.h), with XFER_ERR_FLASH: the answer to
 * ENTER_UPDATE while the running image is PENDING_VERIFY (fw/main/update_mode.c). */
constexpr int32_t kEspErrOtaRollbackInvalidState = 0x1506;

std::string Hex32(uint32_t value) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%08X", static_cast<unsigned>(value));
    return buf;
}

const char* XferStatusName(uint8_t status) {
    switch (status) {
        case XFER_OK:
            return "XFER_OK";
        case XFER_READY:
            return "XFER_READY";
        case XFER_ERR_SHA256:
            return "XFER_ERR_SHA256";
        case XFER_ERR_SHORT:
            return "XFER_ERR_SHORT";
        case XFER_ERR_TOO_LARGE:
            return "XFER_ERR_TOO_LARGE";
        case XFER_ERR_RESTARTED:
            return "XFER_ERR_RESTARTED";
        case XFER_ERR_ABORTED:
            return "XFER_ERR_ABORTED";
        case XFER_ERR_TIMEOUT:
            return "XFER_ERR_TIMEOUT";
        case XFER_ERR_FLASH:
            return "XFER_ERR_FLASH";
        case XFER_ERR_IMAGE:
            return "XFER_ERR_IMAGE";
        case XFER_ERR_PROTOCOL:
            return "XFER_ERR_PROTOCOL";
        default:
            return nullptr;
    }
}

const char* XferStatusMeaning(uint8_t status) {
    switch (status) {
        case XFER_OK:
            return "installed";
        case XFER_READY:
            return "update mode entered";
        case XFER_ERR_SHA256:
            return "the bytes received do not hash to the image's SHA-256";
        case XFER_ERR_SHORT:
            return "END came before every byte";
        case XFER_ERR_TOO_LARGE:
            return "the image is larger than the dash's update slot";
        case XFER_ERR_RESTARTED:
            return "a second BEGIN mid-transfer";
        case XFER_ERR_ABORTED:
            return "the host aborted";
        case XFER_ERR_TIMEOUT:
            return "the dash received nothing for 3 s";
        case XFER_ERR_FLASH:
            return "writing the update slot failed";
        case XFER_ERR_IMAGE:
            return "the dash rejected the image: a bad header, or not signed with the key of the firmware it runs. "
                   "A dash on an official release takes a build of your own only by cable (idf.py flash)";
        case XFER_ERR_PROTOCOL:
            return "a malformed request (or a baud the dash does not switch to)";
        default:
            return "an unknown status";
    }
}

struct Result {
    uint8_t status;
    int32_t err;
};

std::optional<Result> ParseResult(const DashFrame& frame) {
    if (frame.type != TELEM_PKT_XFER_RESULT || frame.payload.size() < sizeof(telemetry_xfer_result_t)) {
        return std::nullopt;
    }
    telemetry_xfer_result_t wire;
    std::memcpy(&wire, frame.payload.data(), sizeof(wire));
    return Result{wire.status, wire.err};
}

std::optional<telemetry_xfer_ack_t> ParseAck(const DashFrame& frame) {
    if (frame.type != TELEM_PKT_XFER_ACK || frame.payload.size() < sizeof(telemetry_xfer_ack_t)) {
        return std::nullopt;
    }
    telemetry_xfer_ack_t ack;
    std::memcpy(&ack, frame.payload.data(), sizeof(ack));
    return ack;
}

}  // namespace

std::string DescribeXferStatus(uint8_t status, int32_t esp_err) {
    const char* name = XferStatusName(status);
    std::string text = name ? std::string(name) : "status " + std::to_string(status);
    text += ": ";
    if (status == XFER_ERR_FLASH && esp_err == kEspErrOtaRollbackInvalidState) {
        text += "the firmware it runs has not passed its self-test yet, try again 10 s after its boot";
    } else {
        text += XferStatusMeaning(status);
    }
    if (esp_err != 0) {
        text += " (esp_err " + Hex32(static_cast<uint32_t>(esp_err)) + ")";
    }
    return text;
}

FirmwareSender::FirmwareSender(XferLink& link, XferClock clock, LogSink log)
    : m_link(link), m_clock(std::move(clock)), m_log(std::move(log)) {}

void FirmwareSender::Log(const std::string& message) const {
    if (m_log) m_log(LogLevel::kInfo, message);
}

bool FirmwareSender::Start(std::vector<uint8_t> image, uint8_t seq, uint8_t dash_layout, uint32_t baud) {
    if (Running()) {
        return false;
    }

    m_result.reset();
    m_image = std::move(image);
    m_base_baud = m_link.Baud();
    m_baud = baud;
    m_reader.Reset();
    m_acked = 0;
    m_sent = 0;
    m_sent_hi = 0;
    m_rewind_guard = -1;
    m_last_ack_offset = -1;
    m_resends = 0;

    /* Before a single byte goes out: a wrong file must not take the dash's
     * display away for nothing. */
    m_check = CheckFirmwareImage(m_image);
    if (!m_check.ok()) {
        m_phase = Phase::kDone;
        m_result = FirmwareUpdateResult{FirmwareUpdateResult::Code::kBadImage, m_check.message, std::nullopt, 0, false};
        return false;
    }
    std::string layout_error = CheckFirmwareLayout(m_check.layout, dash_layout);
    if (!layout_error.empty()) {
        m_phase = Phase::kDone;
        m_result = FirmwareUpdateResult{FirmwareUpdateResult::Code::kWrongLayout, std::move(layout_error), std::nullopt,
                                        0, false};
        return false;
    }

    m_phase = Phase::kAwaitReady;
    uint8_t payload[TELEM_CMD_HEADER_SIZE + sizeof(uint32_t)] = {
        static_cast<uint8_t>(SYS_CMD_ENTER_UPDATE),
        seq,
        static_cast<uint8_t>(baud),
        static_cast<uint8_t>(baud >> 8),
        static_cast<uint8_t>(baud >> 16),
        static_cast<uint8_t>(baud >> 24),
    };
    std::vector<uint8_t> out;
    for (int i = 0; i < kCommandRepeats; i++) {
        AppendFrame(out, TELEM_PKT_SYSTEM, payload, sizeof(payload));
    }
    m_deadline = m_clock() + kXferReadyTimeout;
    return WriteBytes(out);
}

void FirmwareSender::Tick() {
    if (!Running()) {
        return;
    }
    if (!m_link.IsOpen()) {
        FailPortLost();
        return;
    }

    const Ms now = m_clock();
    if (m_phase == Phase::kSettle) {
        OnSettle(now);
        return;
    }

    const std::vector<DashFrame> frames = ReadFrames();
    if (!m_link.IsOpen()) {
        FailPortLost();  // the read failed
        return;
    }
    switch (m_phase) {
        case Phase::kAwaitReady:
            OnAwaitReady(frames, now);
            break;
        case Phase::kAwaitBeginAck:
            OnAwaitBeginAck(frames, now);
            break;
        case Phase::kSending:
            OnSending(frames, now);
            break;
        case Phase::kAwaitResult:
            OnAwaitResult(frames, now);
            break;
        case Phase::kIdle:
        case Phase::kSettle:
        case Phase::kDone:
            break;
    }
}

void FirmwareSender::Cancel() {
    if (Running()) {
        Fail(FirmwareUpdateResult::Code::kCancelled, "cancelled");
    }
}

/* ── Phases ───────────────────────────────────────────────────────────── */

void FirmwareSender::OnAwaitReady(const std::vector<DashFrame>& frames, Ms now) {
    for (const DashFrame& frame : frames) {
        const auto result = ParseResult(frame);
        if (!result) {
            continue;  // DEVICE_INFO and the like
        }
        if (result->status != XFER_READY) {
            Fail(FirmwareUpdateResult::Code::kRefused,
                 "the dash refused ENTER_UPDATE " + std::to_string(m_baud) + ": " +
                     DescribeXferStatus(result->status, result->err),
                 static_cast<xfer_status_t>(result->status), result->err);
            return;
        }
        /* READY left the dash at the old rate; it switches once that is out, and
         * reinstalls its UART driver. Follow, then give it kXferBaudSettle. */
        if (m_baud != m_link.Baud() && !m_link.SetBaud(m_baud)) {
            Fail(FirmwareUpdateResult::Code::kPortLost,
                 "the serial port would not switch to " + std::to_string(m_baud) + " baud");
            return;
        }
        Log("update-fw: update mode at " + std::to_string(m_baud) + " baud");
        m_phase = Phase::kSettle;
        m_deadline = now + kXferBaudSettle;
        return;
    }
    if (now >= m_deadline) {
        Fail(FirmwareUpdateResult::Code::kNoReady,
             "no READY within 3 s of ENTER_UPDATE: is the dash running a firmware with update mode (protocol 1.1 or "
             "later)?");
    }
}

void FirmwareSender::OnSettle(Ms now) {
    DiscardInput();  // the bytes around the switch are noise at either rate
    if (now < m_deadline) {
        return;
    }
    m_reader.Reset();

    telemetry_xfer_begin_t begin{};
    begin.kind = TELEM_XFER_KIND_FIRMWARE;
    begin.size = static_cast<uint32_t>(m_image.size());
    xfer_sha256_t hash;
    xfer_sha256_init(&hash);
    xfer_sha256_update(&hash, m_image.data(), m_image.size());
    xfer_sha256_final(&hash, begin.sha256);
    std::memcpy(begin.version, m_check.version.data(), std::min(m_check.version.size(), sizeof(begin.version)));

    std::vector<uint8_t> out;
    AppendFrame(out, TELEM_PKT_XFER_BEGIN, &begin, sizeof(begin));
    m_phase = Phase::kAwaitBeginAck;
    m_deadline = now + kXferBeginAckTimeout;
    WriteBytes(out);
}

void FirmwareSender::OnAwaitBeginAck(const std::vector<DashFrame>& frames, Ms now) {
    for (const DashFrame& frame : frames) {
        if (const auto result = ParseResult(frame)) {
            Fail(FirmwareUpdateResult::Code::kRefused,
                 "the dash refused BEGIN: " + DescribeXferStatus(result->status, result->err),
                 static_cast<xfer_status_t>(result->status), result->err);
            return;
        }
        const auto ack = ParseAck(frame);
        if (ack && ack->next_offset == 0) {
            Log("update-fw: sending " + std::to_string(m_image.size()) + " bytes, version " + m_check.version);
            m_phase = Phase::kSending;
            m_last_ack_time = now;
            m_last_ack_offset = 0;
            SendWindow();
            return;
        }
    }
    if (now >= m_deadline) {
        Fail(FirmwareUpdateResult::Code::kNoBeginAck, "no ACK to BEGIN within 3 s");
    }
}

void FirmwareSender::OnSending(const std::vector<DashFrame>& frames, Ms now) {
    const uint32_t size = static_cast<uint32_t>(m_image.size());
    for (const DashFrame& frame : frames) {
        if (const auto result = ParseResult(frame)) {
            Fail(FirmwareUpdateResult::Code::kDashFailed,
                 "the dash aborted at " + std::to_string(m_acked) + " of " + std::to_string(size) +
                     " bytes: " + DescribeXferStatus(result->status, result->err),
                 static_cast<xfer_status_t>(result->status), result->err);
            return;
        }
        const auto ack = ParseAck(frame);
        if (!ack || ack->next_offset > size) {
            continue;
        }
        m_last_ack_time = now;
        const uint32_t boundary = BlockEndAtOrBelow(ack->next_offset);
        const uint32_t expected = ExpectedCrc(boundary);
        if (ack->block_crc32 != expected) {
            if (!Resend(now, "the ACK for the block ending at " + std::to_string(boundary) + " has CRC-32 " +
                                 Hex32(ack->block_crc32) + ", not " + Hex32(expected))) {
                return;
            }
            continue;
        }
        if (boundary > m_acked) {
            m_acked = boundary;
            m_resends = 0;
        }
        /* Not a fresh block ACK: the dash saw a gap, or answers a resend. Go back to
         * where it stands, unless an earlier rewind is still in flight. */
        const bool gap = ack->next_offset != boundary || ack->next_offset == m_last_ack_offset;
        if (gap && ack->next_offset < m_sent && static_cast<int64_t>(ack->next_offset) > m_rewind_guard) {
            Rewind(std::max(ack->next_offset, m_acked));
        }
        m_last_ack_offset = ack->next_offset;
    }

    if (m_acked == size) {
        std::vector<uint8_t> out;
        AppendFrame(out, TELEM_PKT_XFER_END, nullptr, 0);
        m_phase = Phase::kAwaitResult;
        m_deadline = now + kXferResultTimeout;
        WriteBytes(out);
        return;
    }
    if (now - m_last_ack_time >= kXferAckTimeout && !Resend(now, "no ACK for 1 s")) {
        return;
    }
    SendWindow();
}

void FirmwareSender::OnAwaitResult(const std::vector<DashFrame>& frames, Ms now) {
    for (const DashFrame& frame : frames) {
        const auto result = ParseResult(frame);
        if (!result) {
            continue;  // a late ACK
        }
        if (result->status == XFER_OK) {
            Finish(FirmwareUpdateResult{FirmwareUpdateResult::Code::kOk, "", XFER_OK, 0, false});
        } else {
            Fail(FirmwareUpdateResult::Code::kDashFailed, DescribeXferStatus(result->status, result->err),
                 static_cast<xfer_status_t>(result->status), result->err);
        }
        return;
    }
    if (now >= m_deadline) {
        Fail(FirmwareUpdateResult::Code::kNoResult, "no RESULT within 10 s of END");
    }
}

/* ── The window ───────────────────────────────────────────────────────── */

void FirmwareSender::SendWindow() {
    const uint32_t size = static_cast<uint32_t>(m_image.size());
    const uint32_t limit = static_cast<uint32_t>(std::min<uint64_t>(size, static_cast<uint64_t>(m_acked) + kWindow));
    m_sent = std::max(m_sent, m_acked);  // a rewind the ACKs have since overtaken

    /* 10 bits a byte on the line (8N1). At least one frame, whatever the baud. */
    const uint64_t bytes_per_second = m_link.Baud() / 10u;
    const auto budget_ms = static_cast<uint64_t>(kXferWriteBudget.count());
    const size_t budget = std::max<size_t>(kDataFrameMax, static_cast<size_t>(bytes_per_second * budget_ms / 1000));

    std::vector<uint8_t> out;
    telemetry_xfer_data_t data;
    while (m_sent < limit && out.size() + kDataFrameMax <= budget) {
        const uint32_t block_end = (m_sent / kBlock + 1) * kBlock;
        const uint32_t n = std::min({kDataMax, limit - m_sent, block_end - m_sent});
        data.offset = m_sent;
        std::memcpy(data.data, m_image.data() + m_sent, n);
        AppendFrame(out, TELEM_PKT_XFER_DATA, &data, static_cast<uint8_t>(TELEM_XFER_DATA_HEADER + n));
        m_sent += n;
    }
    m_sent_hi = std::max(m_sent_hi, m_sent);
    if (!out.empty()) {
        WriteBytes(out);
    }
}

void FirmwareSender::Rewind(uint32_t offset) {
    m_sent = offset;
    m_rewind_guard = m_sent_hi;
}

bool FirmwareSender::Resend(Ms now, const std::string& why) {
    if (++m_resends > kXferMaxResends) {
        Fail(FirmwareUpdateResult::Code::kTooManyResends, "the block at byte " + std::to_string(m_acked) + ": " +
                                                              std::to_string(kXferMaxResends) +
                                                              " resends without progress (" + why + ")");
        return false;
    }
    Log("update-fw: resending from byte " + std::to_string(m_acked) + ": " + why);
    Rewind(m_acked);
    m_last_ack_time = now;
    return true;
}

uint32_t FirmwareSender::BlockEndAtOrBelow(uint32_t offset) const {
    return offset == m_image.size() ? offset : offset - offset % kBlock;
}

uint32_t FirmwareSender::ExpectedCrc(uint32_t block_end) const {
    if (block_end == 0) {
        return 0;  // the ACK to BEGIN
    }
    const uint32_t start = (block_end - 1) / kBlock * kBlock;
    return telemetry_crc32(m_image.data() + start, block_end - start);
}

/* ── The link ─────────────────────────────────────────────────────────── */

std::vector<DashFrame> FirmwareSender::ReadFrames() {
    std::vector<DashFrame> frames;
    uint8_t buf[kReadChunk];
    for (int i = 0; i < kReadsPerTick; i++) {
        const size_t n = m_link.Read(buf, sizeof(buf));
        if (n == 0) {
            break;
        }
        for (DashStreamEvent& event : m_reader.Feed(buf, n)) {
            if (auto* line = std::get_if<DashLogLine>(&event)) {
                if (m_log) m_log(LogLevel::kDash, "dash: " + line->text);
            } else {
                frames.push_back(std::move(std::get<DashFrame>(event)));
            }
        }
    }
    return frames;
}

void FirmwareSender::DiscardInput() {
    uint8_t buf[kReadChunk];
    for (int i = 0; i < kReadsPerTick && m_link.Read(buf, sizeof(buf)) > 0; i++) {
    }
}

bool FirmwareSender::WriteBytes(const std::vector<uint8_t>& bytes) {
    if (m_link.Write(bytes.data(), bytes.size())) {
        return true;
    }
    FailPortLost();
    return false;
}

void FirmwareSender::FailPortLost() {
    Fail(FirmwareUpdateResult::Code::kPortLost, "lost the serial port at " + std::to_string(m_acked) + " of " +
                                                    std::to_string(m_image.size()) + " bytes (cable pulled?)");
}

void FirmwareSender::AppendFrame(std::vector<uint8_t>& out, uint8_t type, const void* payload, uint8_t len) {
    uint8_t frame[TELEMETRY_MAX_FRAME_SIZE];
    const size_t n = telemetry_frame_build(type, payload, len, frame, sizeof(frame));
    out.insert(out.end(), frame, frame + n);
}

/* ── Ending ───────────────────────────────────────────────────────────── */

void FirmwareSender::Fail(FirmwareUpdateResult::Code code, std::string reason,
                          std::optional<xfer_status_t> dash_status, int32_t esp_err) {
    /* The dash is in update mode from READY on, until it sends a RESULT of its own.
     * ABORT lets it resume at once rather than after its 3 s timeout. Before READY
     * it is still at the old rate: an ABORT there would be noise. */
    const bool dash_updating = m_phase == Phase::kSettle || m_phase == Phase::kAwaitBeginAck ||
                               m_phase == Phase::kSending || m_phase == Phase::kAwaitResult;
    if (dash_updating && !dash_status && m_link.IsOpen()) {
        std::vector<uint8_t> out;
        AppendFrame(out, TELEM_PKT_XFER_ABORT, nullptr, 0);
        m_link.Write(out.data(), out.size());
    }
    const bool may_be_installed = m_phase == Phase::kAwaitResult && !dash_status;
    Finish(FirmwareUpdateResult{code, std::move(reason), dash_status, esp_err, may_be_installed});
}

void FirmwareSender::Finish(FirmwareUpdateResult result) {
    /* After OK the dash reboots at its normal rate; after a failure it goes back
     * to it. A closed port keeps the rate for its next open. */
    if (m_link.Baud() != m_base_baud) {
        m_link.SetBaud(m_base_baud);
    }
    m_phase = Phase::kDone;
    m_result = std::move(result);
}
