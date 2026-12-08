/**
 * @file firmware_sender.h
 * @brief The host's side of a firmware update over XFER (#125): the image goes out
 *        through an XferLink, one Tick() at a time.
 *
 *   Start(image) --ENTER_UPDATE(baud)--> READY at 115200 --switch the baud, 100 ms-->
 *   BEGIN --> ACK(0) --> DATA, at most two 4 KB blocks unacknowledged --> END --> RESULT
 *
 * - **Start()** checks the image (firmware_image.h) first, and that it is for the dash's
 *   partition layout. A refused image ends the update before anything is written. Then ENTER_UPDATE goes out 3 times with one seq.
 * - **READY** must come within 3 s at the link's first baud; then the link switches to
 *   the transfer baud. Any other RESULT is the dash refusing.
 * - **DATA** chunks are 60 bytes, cut at every block boundary, so a block ends on a
 *   chunk and a resend from a block boundary starts on one. Each Tick() writes at most
 *   kXferWriteBudget of line time, so a write never runs into the port's timeout.
 * - **Each ACK** is checked against the CRC-32 of the block it closes (the last block
 *   boundary at or below its offset). A match moves progress() forward. A mismatch, or
 *   1 s without an ACK, resends from the last acknowledged offset; five resends without
 *   progress send ABORT and fail. An ACK that repeats an offset, or stops inside a
 *   block, is the dash pointing at a gap: the sender resends from there, unless the
 *   offset is inside what was in flight at the last rewind (those come from the
 *   rewind's own repeats).
 * - **END** waits up to 10 s for RESULT (esp_ota_end() checks the signature).
 *
 * Every ending puts the link back at the baud it had at Start(): the dash reboots at
 * 115200 after OK and returns to it after a failure. A failure while the dash is in
 * update mode also sends ABORT, so it resumes at once instead of after its own 3 s.
 * What the dash logs meanwhile goes to the LogSink as LogLevel::kDash, "dash: ...".
 *
 * Mirrors tools/xfer_send.py. Protocol: docs/architecture/firmware-update.md.
 * Platform-free and not thread-safe; tested in tests/exporter/test_firmware_sender.cpp.
 */

#ifndef FIRMWARE_SENDER_H
#define FIRMWARE_SENDER_H

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "common/log_sink.h"
#include "firmware_image.h"
#include "io/serial/dash_stream_reader.h"
#include "telemetry_protocol.h"
#include "xfer_link.h"

/* The dash's normal rate (fw/main/host_link.h HOST_LINK_BAUD), where READY comes. */
constexpr uint32_t kXferBaseBaud = 115200;
/* The transfer's: one the dash switches to (update_mode_accepts() in fw/main/update_mode.c). */
constexpr uint32_t kXferDefaultBaud = 921600;

constexpr std::chrono::milliseconds kXferReadyTimeout{3000};
/* After READY the dash reinstalls its UART driver; BEGIN waits this long. */
constexpr std::chrono::milliseconds kXferBaudSettle{100};
constexpr std::chrono::milliseconds kXferBeginAckTimeout{3000};
/* Well inside the dash's TELEM_XFER_TIMEOUT_MS without a frame. */
constexpr std::chrono::milliseconds kXferAckTimeout{1000};
constexpr int kXferMaxResends = 5;
constexpr std::chrono::milliseconds kXferResultTimeout{10000};
/* Line time one Tick() writes at most: 4.6 KB at 921600, 576 bytes at 115200. Bounds
 * how long a write blocks, far under Serial's 500 ms write timeout. */
constexpr std::chrono::milliseconds kXferWriteBudget{50};

struct FirmwareUpdateProgress {
    uint32_t acked = 0;  // bytes the dash has written and acknowledged
    uint32_t total = 0;  // the image's size; 0 before Start()
};

struct FirmwareUpdateResult {
    enum class Code {
        kOk,              // RESULT OK: the dash reboots into the image
        kBadImage,        // the image check refused it; nothing was written
        kWrongLayout,     // the image is for another partition layout; nothing was written
        kPortLost,        // a write, read or baud switch failed: the cable is out
        kNoReady,         // no RESULT READY within 3 s of ENTER_UPDATE
        kRefused,         // the dash answered ENTER_UPDATE or BEGIN with an error
        kNoBeginAck,      // no ACK to BEGIN within 3 s
        kTooManyResends,  // five resends of one block without progress
        kDashFailed,      // the dash aborted mid-transfer, or rejected the image after END
        kNoResult,        // no RESULT within 10 s of END
        kCancelled,       // Cancel()
    };

    Code code = Code::kOk;
    std::string reason;                        // why it failed, one line; empty on kOk
    std::optional<xfer_status_t> dash_status;  // the RESULT that decided it, when the dash sent one
    int32_t esp_err = 0;                       // that RESULT's esp_err_t
    bool may_be_installed = false;             // failed after END with no RESULT: the dash has every byte

    bool ok() const { return code == Code::kOk; }
};

/** @brief "XFER_ERR_IMAGE: ..." for a RESULT, with its esp_err_t when there is one. A dash
 *         whose running image has not passed its self-test yet says so, not "flash". */
std::string DescribeXferStatus(uint8_t status, int32_t esp_err);

class FirmwareSender {
 public:
    /** @p link and the clock must outlive the sender. @p log may be empty. */
    FirmwareSender(XferLink& link, XferClock clock, LogSink log = {});
    FirmwareSender(const FirmwareSender&) = delete;
    FirmwareSender& operator=(const FirmwareSender&) = delete;

    /**
     * @brief Check @p image and, when it passes, send ENTER_UPDATE.
     * @param seq   ENTER_UPDATE's seq: the caller's command counter, so the dash's
     *              (COMMAND, SEQ) dedupe never drops a second attempt.
     * @param dash_layout  DEVICE_INFO's layout: an image for another one is refused.
     * @param baud  The transfer's baud, one the dash accepts.
     * @return false when it did not start: result() says why. A refused image writes nothing.
     */
    bool Start(std::vector<uint8_t> image, uint8_t seq, uint8_t dash_layout, uint32_t baud = kXferDefaultBaud);

    /** @brief Read what the dash sent and write what is due. Call often; a no-op unless Running(). */
    void Tick();

    /** @brief End now: ABORT if the dash is in update mode, the baud back, kCancelled. */
    void Cancel();

    bool Running() const { return m_phase != Phase::kIdle && m_phase != Phase::kDone; }
    bool Finished() const { return m_result.has_value(); }

    /** @brief Bytes acknowledged out of the image's size. Never decreases during one update. */
    FirmwareUpdateProgress progress() const { return {m_acked, static_cast<uint32_t>(m_image.size())}; }

    /** @brief How the update ended; empty while it runs. */
    const std::optional<FirmwareUpdateResult>& result() const { return m_result; }

    /** @brief The image's check, with its version once Start() has run. */
    const FirmwareImageCheck& image() const { return m_check; }

 private:
    enum class Phase { kIdle, kAwaitReady, kSettle, kAwaitBeginAck, kSending, kAwaitResult, kDone };

    using Ms = std::chrono::milliseconds;

    void Log(const std::string& message) const;

    /* Reading: every frame since the last call; log lines go to the sink. */
    std::vector<DashFrame> ReadFrames();
    void DiscardInput();

    /* Writing: false (and the update ended with kPortLost) when the port is gone. */
    bool WriteBytes(const std::vector<uint8_t>& bytes);
    static void AppendFrame(std::vector<uint8_t>& out, uint8_t type, const void* payload, uint8_t len);

    void OnAwaitReady(const std::vector<DashFrame>& frames, Ms now);
    void OnSettle(Ms now);
    void OnAwaitBeginAck(const std::vector<DashFrame>& frames, Ms now);
    void OnSending(const std::vector<DashFrame>& frames, Ms now);
    void OnAwaitResult(const std::vector<DashFrame>& frames, Ms now);

    void SendWindow();
    void Rewind(uint32_t offset);
    /* Rewind to the last acknowledged offset; false (and failed) after too many. */
    bool Resend(Ms now, const std::string& why);
    uint32_t ExpectedCrc(uint32_t block_end) const;
    uint32_t BlockEndAtOrBelow(uint32_t offset) const;

    void Fail(FirmwareUpdateResult::Code code, std::string reason, std::optional<xfer_status_t> dash_status = {},
              int32_t esp_err = 0);
    void FailPortLost();
    void Finish(FirmwareUpdateResult result);

    XferLink& m_link;
    XferClock m_clock;
    LogSink m_log;

    Phase m_phase = Phase::kIdle;
    std::optional<FirmwareUpdateResult> m_result;
    FirmwareImageCheck m_check;
    std::vector<uint8_t> m_image;
    uint32_t m_base_baud = kXferBaseBaud;
    uint32_t m_baud = kXferDefaultBaud;
    DashStreamReader m_reader;
    Ms m_deadline{0};  // of the current wait: READY, the settle, BEGIN's ACK, RESULT

    uint32_t m_acked = 0;          // every byte below is written and its block's CRC-32 matched
    uint32_t m_sent = 0;           // the next byte to send
    uint32_t m_sent_hi = 0;        // the highest byte sent so far
    int64_t m_rewind_guard = -1;   // m_sent_hi at the last rewind; gap ACKs at or below it are its echoes
    int64_t m_last_ack_offset = -1;
    Ms m_last_ack_time{0};
    int m_resends = 0;  // since progress last moved
};

#endif /* FIRMWARE_SENDER_H */
