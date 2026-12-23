/**
 * Host tests for the exporter's firmware sender (io/xfer/firmware_sender.cpp, #125).
 *
 * The sender talks to an in-memory dash through its XferLink. That dash is the
 * firmware's own code: every byte goes through telemetry_consumer (ENTER_UPDATE
 * deduped by seq, XFER frames into the ring) and into libs/fw_update over a RAM
 * sink, as fw/main/update_mode.c wires them. Only the board around them is faked:
 *
 *   - Each side has a baud. A byte sent at a rate the other side is not at is
 *     lost, so a sender that switches at the wrong moment never gets through.
 *   - READY leaves at 115200, then the dash switches; after OK or an abort it is
 *     back at 115200 (a reboot, or update_mode.c's reconfigure).
 *   - Faults on request: an ACK dropped or its CRC-32 flipped, a DATA chunk lost,
 *     the cable pulled after N bytes, a dash that never answers ENTER_UPDATE.
 *
 * One clock drives both sides, 16 ms a tick, like the session. Nothing sleeps.
 */

#include <unity.h>

#include <chrono>
#include <cstring>
#include <deque>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "fw_update.h"
#include "io/xfer/firmware_sender.h"
#include "telemetry_consumer.h"
#include "telemetry_protocol.h"

/* ── The clock ───────────────────────────────────────────────────────────── */

static int64_t g_now_ms;
static constexpr int64_t kTickMs = 16;

static std::chrono::milliseconds clock_now() { return std::chrono::milliseconds(g_now_ms); }
static uint32_t dash_now() { return static_cast<uint32_t>(g_now_ms); }

/* ── The in-memory dash ──────────────────────────────────────────────────── */

class FakeDash : public XferLink {
 public:
    FakeDash() {
        sink_.kind = TELEM_XFER_KIND_FIRMWARE;
        sink_.capacity = kFirmwareSlotSize;
        sink_.ops = {SinkBegin, SinkWrite, SinkEnd, SinkAbort, SinkSetBoot, this};
        const fw_update_config_t cfg = {&sink_, 1, SendToHost, this};
        fw_update_init(&update_, &cfg);
    }
    FakeDash(const FakeDash&) = delete;
    FakeDash& operator=(const FakeDash&) = delete;

    /* ── XferLink: the host's end of the cable ── */

    bool Write(const uint8_t* data, size_t len) override {
        if (!open_) return false;
        for (size_t i = 0; i < len; i++) {
            if (pull_cable_after >= 0 && static_cast<int64_t>(bytes_from_host) >= pull_cable_after) {
                open_ = false;
                return false;
            }
            bytes_from_host++;
            if (host_baud_ != dash_baud_) {
                continue;  // noise at the dash's rate: never a frame
            }
            if (telemetry_consumer_feed_byte(data[i]) == TELEM_PACKET_READY) {
                Service();
            }
        }
        return true;
    }

    size_t Read(uint8_t* buffer, size_t capacity) override {
        if (!open_) return 0;
        size_t n = 0;
        while (n < capacity && !to_host_.empty()) {
            const auto [byte, baud] = to_host_.front();
            to_host_.pop_front();
            if (baud == host_baud_) {
                buffer[n++] = byte;  // else it arrived as noise, and is lost
            }
        }
        return n;
    }

    bool SetBaud(uint32_t baud) override {
        host_baud_ = baud;
        return true;
    }
    uint32_t Baud() const override { return host_baud_; }
    bool IsOpen() const override { return open_; }

    /* ── The dash's own loop: its timeout ── */

    void Tick() {
        fw_update_tick(&update_, dash_now());
        AfterFrames();
    }

    fw_update_state_t State() const { return fw_update_state(&update_); }
    xfer_status_t Status() const { return fw_update_status(&update_); }

    /* ── Knobs ── */

    bool answers_enter_update = true;  // false: a dash without update mode (the simulation, pre-1.1)
    bool pending_verify = false;       // true: the running image has not passed its self-test yet
    bool answers_end = true;           // false: every RESULT after END is lost
    bool switches_baud = true;         // false: READY goes out, the UART never switches
    std::map<uint32_t, int> drop_acks;     // next_offset -> how many of those ACKs to lose
    std::map<uint32_t, int> corrupt_acks;  // next_offset -> how many to flip the CRC-32 of
    int64_t lose_data_at = -1;             // the offset of a DATA chunk to lose, once
    int64_t pull_cable_after = -1;         // host bytes after which the cable is out
    esp_err_t end_err = ESP_OK;            // what the sink's end (esp_ota_end) returns

    /* ── What happened ── */

    std::vector<uint8_t> slot;          // what the sink was given
    std::vector<uint32_t> data_offsets; // every DATA offset the dash parsed, in order
    size_t bytes_from_host = 0;
    int enter_update_count = 0;
    uint32_t enter_update_baud = 0;
    int set_boot_calls = 0;
    int abort_calls = 0;
    int acks_dropped = 0;
    int acks_corrupted = 0;

 private:
    static bool Accepts(uint32_t baud) {
        return baud == 0 || baud == 115200 || baud == 230400 || baud == 460800 || baud == 921600;
    }

    void Service() {
        telemetry_command_t cmd;
        while (telemetry_consumer_take_command(&cmd)) {
            if (cmd.command != SYS_CMD_ENTER_UPDATE || !answers_enter_update) {
                continue;
            }
            uint32_t baud = 0;
            std::memcpy(&baud, cmd.args, sizeof(baud));
            enter_update_count++;
            enter_update_baud = baud;
            if (!Accepts(baud)) {
                const telemetry_xfer_result_t r = {static_cast<uint8_t>(XFER_ERR_PROTOCOL), 0};
                Emit(TELEM_PKT_XFER_RESULT, &r, sizeof(r));  // update_mode_refuse()
                continue;
            }
            if (pending_verify) {
                const telemetry_xfer_result_t r = {static_cast<uint8_t>(XFER_ERR_FLASH), 0x1506};
                Emit(TELEM_PKT_XFER_RESULT, &r, sizeof(r));  // update_mode_refuse_unconfirmed()
                continue;
            }
            telemetry_consumer_clear_xfer();
            EmitLine("W (5120) UPDATE: update mode at " + std::to_string(baud) + " baud");
            fw_update_start(&update_, dash_now());  // READY, at 115200
            if (switches_baud) {
                dash_baud_ = baud == 0 ? 115200 : baud;
            }
        }

        telemetry_xfer_frame_t f;
        while (telemetry_consumer_take_xfer(&f)) {
            if (f.type == TELEM_PKT_XFER_DATA) {
                uint32_t offset = 0;
                std::memcpy(&offset, f.payload, sizeof(offset));
                data_offsets.push_back(offset);
                if (static_cast<int64_t>(offset) == lose_data_at) {
                    lose_data_at = -1;
                    continue;
                }
            }
            fw_update_on_frame(&update_, f.type, f.payload, f.len, dash_now());
        }
        AfterFrames();
    }

    /* The RESULT went out at the transfer's rate; then the dash reboots (OK) or
     * reinstalls its UART at 115200 (an abort). */
    void AfterFrames() {
        const fw_update_state_t state = fw_update_state(&update_);
        if (state == FW_UPDATE_DONE || state == FW_UPDATE_ABORT) {
            dash_baud_ = 115200;
        }
    }

    void Emit(uint8_t type, const void* payload, uint8_t len) {
        uint8_t frame[TELEMETRY_MAX_FRAME_SIZE];
        const size_t n = telemetry_frame_build(type, payload, len, frame, sizeof(frame));
        for (size_t i = 0; i < n; i++) to_host_.emplace_back(frame[i], dash_baud_);
    }

    void EmitLine(const std::string& text) {
        for (char c : text + "\r\n") to_host_.emplace_back(static_cast<uint8_t>(c), dash_baud_);
    }

    static bool Take(std::map<uint32_t, int>& faults, uint32_t offset) {
        auto it = faults.find(offset);
        if (it == faults.end() || it->second == 0) return false;
        it->second--;
        return true;
    }

    static void SendToHost(void* user, uint8_t type, const void* payload, uint8_t len) {
        auto* d = static_cast<FakeDash*>(user);
        uint8_t p[TELEMETRY_MAX_PAYLOAD];
        std::memcpy(p, payload, len);
        if (type == TELEM_PKT_XFER_RESULT && p[0] == XFER_OK && !d->answers_end) {
            return;
        }
        if (type == TELEM_PKT_XFER_ACK) {
            telemetry_xfer_ack_t ack;
            std::memcpy(&ack, p, sizeof(ack));
            if (Take(d->drop_acks, ack.next_offset)) {
                d->acks_dropped++;
                return;
            }
            if (Take(d->corrupt_acks, ack.next_offset)) {
                d->acks_corrupted++;
                ack.block_crc32 ^= 0x00010000u;
                std::memcpy(p, &ack, sizeof(ack));
            }
        }
        d->Emit(type, p, len);
    }

    static esp_err_t SinkBegin(void* user, uint32_t) {
        static_cast<FakeDash*>(user)->slot.clear();
        return ESP_OK;
    }
    static esp_err_t SinkWrite(void* user, const uint8_t* data, size_t len) {
        auto* d = static_cast<FakeDash*>(user);
        d->slot.insert(d->slot.end(), data, data + len);
        return ESP_OK;
    }
    static esp_err_t SinkEnd(void* user) { return static_cast<FakeDash*>(user)->end_err; }
    static void SinkAbort(void* user) { static_cast<FakeDash*>(user)->abort_calls++; }
    static esp_err_t SinkSetBoot(void* user) {
        static_cast<FakeDash*>(user)->set_boot_calls++;
        return ESP_OK;
    }

    fw_update_sink_t sink_{};
    fw_update_t update_{};
    bool open_ = true;
    uint32_t host_baud_ = 115200;
    uint32_t dash_baud_ = 115200;
    std::deque<std::pair<uint8_t, uint32_t>> to_host_;  // each byte with the rate it left at
};

/* ── Helpers ─────────────────────────────────────────────────────────────── */

static constexpr uint32_t kBlock = TELEM_XFER_BLOCK_SIZE;
/* Five whole blocks and a short sixth. */
static constexpr uint32_t kImageSize = 5 * kBlock + 1234;

/* make_image() has no telemetry_image_desc_t unless a test writes one: layout 1. */
static constexpr uint8_t kLayout = TELEM_DEVINFO_LAYOUT_AB_OTA;

/* An ESP32-S3 application image whose bytes differ block to block. */
static std::vector<uint8_t> make_image(size_t size = kImageSize, const char* version = "v1.1.0") {
    std::vector<uint8_t> image(size);
    uint32_t x = 0x12345678u;
    for (uint8_t& b : image) {
        x = x * 1664525u + 1013904223u;
        b = static_cast<uint8_t>(x >> 24);
    }
    std::memset(image.data(), 0, kEspAppDescOffset + kEspAppDescSize);
    image[0] = kEspImageMagic;
    image[kEspImageChipIdOffset] = static_cast<uint8_t>(kEsp32S3ChipId);
    image[kEspImageChipIdOffset + 1] = static_cast<uint8_t>(kEsp32S3ChipId >> 8);
    for (int i = 0; i < 4; i++) image[kEspAppDescOffset + i] = static_cast<uint8_t>(kEspAppDescMagic >> (8 * i));
    std::memcpy(&image[kEspAppDescOffset + kEspAppDescVersionOffset], version, std::strlen(version));
    return image;
}

static void set_layout(std::vector<uint8_t>& image, uint8_t layout) {
    const telemetry_image_desc_t desc = {TELEM_IMAGE_DESC_MAGIC, layout, {0, 0, 0}};
    std::memcpy(&image[TELEM_IMAGE_DESC_OFFSET], &desc, sizeof(desc));
}

static std::vector<std::pair<LogLevel, std::string>> g_log;

static LogSink capture_log() {
    return [](LogLevel level, const std::string& message) { g_log.emplace_back(level, message); };
}

static bool logged(const std::string& needle) {
    for (const auto& [level, message] : g_log) {
        if (message.find(needle) != std::string::npos) return true;
    }
    return false;
}

static int64_t g_finished_at_ms;  // the clock at the Tick() that ended the update

/* Tick both sides until the sender ends; progress must never go back. */
static FirmwareUpdateResult run(FirmwareSender& sender, FakeDash& dash, int64_t limit_ms = 120000) {
    uint32_t last = sender.progress().acked;
    while (g_now_ms < limit_ms) {
        sender.Tick();
        TEST_ASSERT_TRUE_MESSAGE(sender.progress().acked >= last, "progress went back");
        last = sender.progress().acked;
        if (sender.Finished()) {
            g_finished_at_ms = g_now_ms;
            return *sender.result();
        }
        dash.Tick();
        g_now_ms += kTickMs;
    }
    TEST_FAIL_MESSAGE("the update never ended");
    return {};
}

/* The first DATA offset at or below the one before it: where the sender went back to. */
static int64_t first_rewind(const std::vector<uint32_t>& offsets) {
    for (size_t i = 1; i < offsets.size(); i++) {
        if (offsets[i] <= offsets[i - 1]) return offsets[i];
    }
    return -1;
}

static void assert_installed(const FirmwareUpdateResult& result, const FakeDash& dash,
                             const std::vector<uint8_t>& image) {
    TEST_ASSERT_TRUE_MESSAGE(result.ok(), result.reason.c_str());
    TEST_ASSERT_EQUAL(FW_UPDATE_DONE, dash.State());
    TEST_ASSERT_EQUAL_size_t(image.size(), dash.slot.size());
    TEST_ASSERT_TRUE_MESSAGE(dash.slot == image, "the image did not arrive byte-equal");
    TEST_ASSERT_EQUAL_INT(1, dash.set_boot_calls);
    TEST_ASSERT_EQUAL_UINT32(kXferBaseBaud, dash.Baud());  // the link is back at 115200
}

void setUp(void) {
    telemetry_consumer_init();
    g_now_ms = 1000;
    g_log.clear();
}
void tearDown(void) {}

/* ── A clean transfer ────────────────────────────────────────────────────── */

void test_an_image_arrives_byte_equal(void) {
    FakeDash dash;
    FirmwareSender sender(dash, clock_now, capture_log());
    const std::vector<uint8_t> image = make_image();

    TEST_ASSERT_TRUE(sender.Start(image, 42, kLayout));
    TEST_ASSERT_TRUE(sender.Running());
    const FirmwareUpdateResult result = run(sender, dash);

    assert_installed(result, dash, image);
    TEST_ASSERT_EQUAL(XFER_OK, result.dash_status.value());
    TEST_ASSERT_TRUE(result.reason.empty());
    /* Three copies of ENTER_UPDATE, one seq: the consumer passed one on. */
    TEST_ASSERT_EQUAL_INT(1, dash.enter_update_count);
    TEST_ASSERT_EQUAL_UINT32(kXferDefaultBaud, dash.enter_update_baud);
    TEST_ASSERT_EQUAL_INT(-1, first_rewind(dash.data_offsets));  // nothing resent
    TEST_ASSERT_EQUAL_STRING("v1.1.0", sender.image().version.c_str());
    /* What the dash logged reached the sink as dash lines. */
    TEST_ASSERT_TRUE(logged("dash: W (5120) UPDATE: update mode at 921600 baud"));
    TEST_ASSERT_FALSE(logged("resending"));
}

void test_progress_never_decreases_and_ends_at_the_image_size(void) {
    FakeDash dash;
    FirmwareSender sender(dash, clock_now);
    const std::vector<uint8_t> image = make_image();

    TEST_ASSERT_EQUAL_UINT32(0, sender.progress().total);
    TEST_ASSERT_TRUE(sender.Start(image, 1, kLayout));
    TEST_ASSERT_EQUAL_UINT32(0, sender.progress().acked);
    TEST_ASSERT_EQUAL_UINT32(kImageSize, sender.progress().total);

    /* run() checks every tick; this one also sees a block boundary on the way. */
    bool saw_a_block = false;
    uint32_t last = 0;
    while (!sender.Finished() && g_now_ms < 60000) {
        sender.Tick();
        const FirmwareUpdateProgress p = sender.progress();
        TEST_ASSERT_TRUE(p.acked >= last);
        TEST_ASSERT_TRUE(p.acked <= p.total);
        saw_a_block = saw_a_block || (p.acked > 0 && p.acked < p.total);
        last = p.acked;
        dash.Tick();
        g_now_ms += kTickMs;
    }
    TEST_ASSERT_TRUE(sender.result()->ok());
    TEST_ASSERT_TRUE(saw_a_block);
    TEST_ASSERT_EQUAL_UINT32(kImageSize, sender.progress().acked);
}

/* An image of whole blocks: the last ACK closes a full block, not a short one. */
void test_an_image_of_whole_blocks_arrives_byte_equal(void) {
    FakeDash dash;
    FirmwareSender sender(dash, clock_now);
    const std::vector<uint8_t> image = make_image(3 * kBlock);
    TEST_ASSERT_TRUE(sender.Start(image, 2, kLayout));
    assert_installed(run(sender, dash), dash, image);
}

void test_a_transfer_at_115200_arrives_byte_equal(void) {
    FakeDash dash;
    FirmwareSender sender(dash, clock_now);
    const std::vector<uint8_t> image = make_image();
    TEST_ASSERT_TRUE(sender.Start(image, 3, kLayout, 115200));
    assert_installed(run(sender, dash), dash, image);
    TEST_ASSERT_EQUAL_UINT32(115200, dash.enter_update_baud);
}

/* ── Resends ─────────────────────────────────────────────────────────────── */

/* The ACKs are cumulative, so a lost one mid-stream is covered by the next. The
 * last one has no next: the sender waits 1 s and resends the last block, and the
 * dash answers the repeat with that ACK again. */
void test_a_dropped_final_ack_resends_from_the_last_acknowledged_offset(void) {
    FakeDash dash;
    dash.drop_acks[kImageSize] = 1;
    FirmwareSender sender(dash, clock_now, capture_log());
    const std::vector<uint8_t> image = make_image();

    TEST_ASSERT_TRUE(sender.Start(image, 4, kLayout));
    const FirmwareUpdateResult result = run(sender, dash);

    assert_installed(result, dash, image);
    TEST_ASSERT_EQUAL_INT(1, dash.acks_dropped);
    TEST_ASSERT_EQUAL_INT64(5 * kBlock, first_rewind(dash.data_offsets));
    TEST_ASSERT_TRUE(logged("resending from byte 20480: no ACK for 1 s"));
}

/* Two in a row mid-transfer: the window (two blocks) stalls, and the resend goes
 * back to the last block the sender saw acknowledged. */
void test_two_dropped_acks_mid_transfer_resend_from_the_last_acknowledged_offset(void) {
    FakeDash dash;
    dash.drop_acks[2 * kBlock] = 1;
    dash.drop_acks[3 * kBlock] = 1;
    FirmwareSender sender(dash, clock_now, capture_log());
    const std::vector<uint8_t> image = make_image();

    TEST_ASSERT_TRUE(sender.Start(image, 5, kLayout));
    assert_installed(run(sender, dash), dash, image);
    TEST_ASSERT_EQUAL_INT(2, dash.acks_dropped);
    TEST_ASSERT_EQUAL_INT64(kBlock, first_rewind(dash.data_offsets));
    TEST_ASSERT_TRUE(logged("resending from byte 4096"));
}

/* The block landed but its ACK carries the wrong CRC-32: not trusted, resent from
 * the block before it. The dash's re-ACK then carries the right one. */
void test_a_crc32_mismatch_resends_from_the_last_acknowledged_offset(void) {
    FakeDash dash;
    dash.corrupt_acks[2 * kBlock] = 1;
    FirmwareSender sender(dash, clock_now, capture_log());
    const std::vector<uint8_t> image = make_image();

    TEST_ASSERT_TRUE(sender.Start(image, 6, kLayout));
    assert_installed(run(sender, dash), dash, image);
    TEST_ASSERT_EQUAL_INT(1, dash.acks_corrupted);
    TEST_ASSERT_EQUAL_INT64(kBlock, first_rewind(dash.data_offsets));
    TEST_ASSERT_TRUE(logged("resending from byte 4096: the ACK for the block ending at 8192 has CRC-32"));
}

/* A chunk lost on the way in (an overrun on the dash): its gap ACK names the
 * offset, and the sender resends from there at once, without waiting 1 s. */
void test_a_lost_data_chunk_is_resent_from_the_dash_gap_ack(void) {
    FakeDash dash;
    dash.lose_data_at = 600;
    FirmwareSender sender(dash, clock_now, capture_log());
    const std::vector<uint8_t> image = make_image();

    TEST_ASSERT_TRUE(sender.Start(image, 7, kLayout));
    assert_installed(run(sender, dash), dash, image);
    TEST_ASSERT_EQUAL_INT64(600, first_rewind(dash.data_offsets));
    TEST_ASSERT_FALSE(logged("no ACK for 1 s"));
}

/* Two blocks whose ACKs never arrive (the ACKs are cumulative, so it takes both
 * in the window to stall it): five resends, then ABORT. The dash aborts on it,
 * the opened slot is discarded and the boot slot untouched. */
void test_five_resends_without_progress_abort_the_transfer(void) {
    FakeDash dash;
    dash.drop_acks[2 * kBlock] = 1000;
    dash.drop_acks[3 * kBlock] = 1000;
    FirmwareSender sender(dash, clock_now, capture_log());

    TEST_ASSERT_TRUE(sender.Start(make_image(), 8, kLayout));
    const FirmwareUpdateResult result = run(sender, dash);

    TEST_ASSERT_EQUAL(FirmwareUpdateResult::Code::kTooManyResends, result.code);
    TEST_ASSERT_EQUAL_STRING("the block at byte 4096: 5 resends without progress (no ACK for 1 s)",
                             result.reason.c_str());
    TEST_ASSERT_FALSE(result.dash_status.has_value());
    TEST_ASSERT_EQUAL(FW_UPDATE_ABORT, dash.State());
    TEST_ASSERT_EQUAL(XFER_ERR_ABORTED, dash.Status());
    TEST_ASSERT_EQUAL_INT(1, dash.abort_calls);
    TEST_ASSERT_EQUAL_INT(0, dash.set_boot_calls);
    TEST_ASSERT_EQUAL_UINT32(kXferBaseBaud, dash.Baud());
    TEST_ASSERT_EQUAL_UINT32(kBlock, sender.progress().acked);
}

/* ── Failures before the transfer ────────────────────────────────────────── */

/* The simulation, or firmware from before update mode: ENTER_UPDATE is ignored. */
void test_a_dash_that_never_answers_ready_fails_within_3_s(void) {
    FakeDash dash;
    dash.answers_enter_update = false;
    FirmwareSender sender(dash, clock_now);
    const int64_t started = g_now_ms;

    TEST_ASSERT_TRUE(sender.Start(make_image(), 9, kLayout));
    const FirmwareUpdateResult result = run(sender, dash);

    TEST_ASSERT_EQUAL(FirmwareUpdateResult::Code::kNoReady, result.code);
    TEST_ASSERT_TRUE(g_finished_at_ms - started <= 3000 + kTickMs);
    TEST_ASSERT_EQUAL_UINT32(kXferBaseBaud, dash.Baud());  // the link's first baud
    /* Three ENTER_UPDATE frames and nothing after: no BEGIN, no ABORT. */
    TEST_ASSERT_EQUAL_size_t(3 * (TELEMETRY_HEADER_SIZE + 6 + TELEMETRY_CRC_SIZE), dash.bytes_from_host);
    TEST_ASSERT_EQUAL_INT(0, dash.enter_update_count);
}

/* READY came, the link switched, and the dash never followed: BEGIN is lost and
 * the link goes back to the baud it started at. */
void test_a_dash_that_never_switches_fails_with_the_link_back_at_its_first_baud(void) {
    FakeDash dash;
    dash.switches_baud = false;
    FirmwareSender sender(dash, clock_now);

    TEST_ASSERT_TRUE(sender.Start(make_image(), 10, kLayout));
    const FirmwareUpdateResult result = run(sender, dash);

    TEST_ASSERT_EQUAL(FirmwareUpdateResult::Code::kNoBeginAck, result.code);
    TEST_ASSERT_EQUAL_UINT32(kXferBaseBaud, dash.Baud());
    TEST_ASSERT_EQUAL_INT(0, dash.set_boot_calls);
}

void test_a_baud_the_dash_does_not_take_is_refused(void) {
    FakeDash dash;
    FirmwareSender sender(dash, clock_now);

    TEST_ASSERT_TRUE(sender.Start(make_image(), 11, kLayout, 1000000));
    const FirmwareUpdateResult result = run(sender, dash);

    TEST_ASSERT_EQUAL(FirmwareUpdateResult::Code::kRefused, result.code);
    TEST_ASSERT_EQUAL(XFER_ERR_PROTOCOL, result.dash_status.value());
    TEST_ASSERT_TRUE(result.reason.find("XFER_ERR_PROTOCOL") != std::string::npos);
    TEST_ASSERT_EQUAL_UINT32(kXferBaseBaud, dash.Baud());
}

/* Right after an install: refused at 115200, and the reason is the self-test, not the flash. */
void test_a_dash_still_in_its_self_test_refuses_and_says_so(void) {
    FakeDash dash;
    dash.pending_verify = true;
    FirmwareSender sender(dash, clock_now);

    TEST_ASSERT_TRUE(sender.Start(make_image(), 18, kLayout));
    const FirmwareUpdateResult result = run(sender, dash);

    TEST_ASSERT_EQUAL(FirmwareUpdateResult::Code::kRefused, result.code);
    TEST_ASSERT_EQUAL_INT32(0x1506, result.esp_err);
    TEST_ASSERT_TRUE(result.reason.find("has not passed its self-test yet") != std::string::npos);
    TEST_ASSERT_TRUE(result.reason.find("writing the update slot failed") == std::string::npos);
    TEST_ASSERT_FALSE(result.may_be_installed);
    TEST_ASSERT_EQUAL_UINT32(kXferBaseBaud, dash.Baud());
}

/* The image check runs before anything is written to the port. */
void test_a_refused_image_writes_nothing(void) {
    std::vector<uint8_t> not_esp = make_image();
    not_esp[0] = 0x7F;
    std::vector<uint8_t> other_chip = make_image();
    other_chip[kEspImageChipIdOffset] = 0x05;
    std::vector<uint8_t> no_desc = make_image();
    no_desc[kEspAppDescOffset] = 0;
    const std::vector<uint8_t> too_large = make_image(kFirmwareSlotSize + 1);
    const std::vector<const std::vector<uint8_t>*> images = {&not_esp, &other_chip, &no_desc, &too_large};

    for (const std::vector<uint8_t>* image : images) {
        FakeDash dash;
        FirmwareSender sender(dash, clock_now);
        TEST_ASSERT_FALSE(sender.Start(*image, 12, kLayout));
        TEST_ASSERT_FALSE(sender.Running());
        TEST_ASSERT_TRUE(sender.Finished());
        TEST_ASSERT_EQUAL(FirmwareUpdateResult::Code::kBadImage, sender.result()->code);
        TEST_ASSERT_EQUAL_STRING(sender.image().message.c_str(), sender.result()->reason.c_str());
        sender.Tick();
        TEST_ASSERT_EQUAL_size_t(0, dash.bytes_from_host);
    }
}

/* #157: a dash still on layout 1 is offered an image for layout 2, and the reverse. */
void test_an_image_for_another_partition_layout_writes_nothing(void) {
    std::vector<uint8_t> layout_2 = make_image();
    set_layout(layout_2, TELEM_DEVINFO_LAYOUT_AB_OTA_KEYS);
    const std::vector<std::pair<std::vector<uint8_t>, uint8_t>> offers = {
        {layout_2, TELEM_DEVINFO_LAYOUT_AB_OTA},
        {make_image(), TELEM_DEVINFO_LAYOUT_AB_OTA_KEYS},
    };

    for (const auto& [image, dash_layout] : offers) {
        FakeDash dash;
        FirmwareSender sender(dash, clock_now);
        TEST_ASSERT_FALSE(sender.Start(image, 20, dash_layout));
        TEST_ASSERT_FALSE(sender.Running());
        TEST_ASSERT_TRUE(sender.Finished());
        TEST_ASSERT_EQUAL(FirmwareUpdateResult::Code::kWrongLayout, sender.result()->code);
        TEST_ASSERT_TRUE(sender.result()->reason.find("cable flash") != std::string::npos);
        TEST_ASSERT_FALSE(sender.result()->may_be_installed);
        sender.Tick();
        TEST_ASSERT_EQUAL_size_t(0, dash.bytes_from_host);
    }
}

void test_a_layout_2_image_installs_on_a_layout_2_dash(void) {
    FakeDash dash;
    FirmwareSender sender(dash, clock_now);
    std::vector<uint8_t> image = make_image();
    set_layout(image, TELEM_DEVINFO_LAYOUT_AB_OTA_KEYS);
    TEST_ASSERT_TRUE(sender.Start(image, 21, TELEM_DEVINFO_LAYOUT_AB_OTA_KEYS));
    assert_installed(run(sender, dash), dash, image);
}

/* ── Failures during and after ───────────────────────────────────────────── */

void test_a_pulled_cable_fails_with_its_reason(void) {
    FakeDash dash;
    dash.pull_cable_after = 10000;
    FirmwareSender sender(dash, clock_now);

    TEST_ASSERT_TRUE(sender.Start(make_image(), 13, kLayout));
    const FirmwareUpdateResult result = run(sender, dash);

    TEST_ASSERT_EQUAL(FirmwareUpdateResult::Code::kPortLost, result.code);
    TEST_ASSERT_TRUE(result.reason.find("lost the serial port") != std::string::npos);
    TEST_ASSERT_FALSE(dash.IsOpen());
    /* A closed port keeps the rate for its next open: 115200, not the transfer's. */
    TEST_ASSERT_EQUAL_UINT32(kXferBaseBaud, dash.Baud());
    TEST_ASSERT_EQUAL_INT(0, dash.set_boot_calls);
}

/* esp_ota_end() refused it (another key's signature): the dash's reason is reported. */
void test_an_image_the_dash_rejects_reports_the_dash_status(void) {
    FakeDash dash;
    dash.end_err = 0x1503;  // ESP_ERR_OTA_VALIDATE_FAILED
    FirmwareSender sender(dash, clock_now);

    TEST_ASSERT_TRUE(sender.Start(make_image(), 14, kLayout));
    const FirmwareUpdateResult result = run(sender, dash);

    TEST_ASSERT_EQUAL(FirmwareUpdateResult::Code::kDashFailed, result.code);
    TEST_ASSERT_EQUAL(XFER_ERR_IMAGE, result.dash_status.value());
    TEST_ASSERT_EQUAL_INT32(0x1503, result.esp_err);
    TEST_ASSERT_TRUE(result.reason.find("XFER_ERR_IMAGE") != std::string::npos);
    TEST_ASSERT_TRUE(result.reason.find("0x00001503") != std::string::npos);
    TEST_ASSERT_FALSE(result.may_be_installed);
    TEST_ASSERT_EQUAL_UINT32(kImageSize, sender.progress().acked);  // every byte was in
    TEST_ASSERT_EQUAL_INT(0, dash.set_boot_calls);
    TEST_ASSERT_EQUAL_UINT32(kXferBaseBaud, dash.Baud());
}

void test_cancel_mid_transfer_aborts_the_dash(void) {
    FakeDash dash;
    FirmwareSender sender(dash, clock_now);

    TEST_ASSERT_TRUE(sender.Start(make_image(), 15, kLayout));
    while (sender.progress().acked == 0 && !sender.Finished() && g_now_ms < 60000) {
        sender.Tick();
        dash.Tick();
        g_now_ms += kTickMs;
    }
    TEST_ASSERT_TRUE_MESSAGE(sender.Running(), "the update ended before a block went through");
    TEST_ASSERT_EQUAL(FW_UPDATE_RECEIVING, dash.State());
    sender.Cancel();

    TEST_ASSERT_TRUE(sender.Finished());
    TEST_ASSERT_EQUAL(FirmwareUpdateResult::Code::kCancelled, sender.result()->code);
    TEST_ASSERT_FALSE(sender.result()->may_be_installed);
    TEST_ASSERT_EQUAL(FW_UPDATE_ABORT, dash.State());
    TEST_ASSERT_EQUAL(XFER_ERR_ABORTED, dash.Status());
    TEST_ASSERT_EQUAL_UINT32(kXferBaseBaud, dash.Baud());
}

/* END is out and its RESULT is not in: the dash has installed the image here, so a
 * cancel, or the 10 s running out, must not claim that it kept the old one. */
void test_an_update_that_ends_after_end_without_a_result_may_be_installed(void) {
    for (const bool cancel : {true, false}) {
        telemetry_consumer_init();
        FakeDash dash;
        dash.answers_end = false;
        FirmwareSender sender(dash, clock_now);

        TEST_ASSERT_TRUE(sender.Start(make_image(), 19, kLayout));
        const int64_t limit = g_now_ms + 60000;
        while (dash.set_boot_calls == 0 && !sender.Finished() && g_now_ms < limit) {
            sender.Tick();
            dash.Tick();
            g_now_ms += kTickMs;
        }
        TEST_ASSERT_EQUAL_INT(1, dash.set_boot_calls);
        TEST_ASSERT_TRUE(sender.Running());
        if (cancel) {
            sender.Cancel();
        } else {
            run(sender, dash);
        }
        TEST_ASSERT_EQUAL(cancel ? FirmwareUpdateResult::Code::kCancelled : FirmwareUpdateResult::Code::kNoResult,
                          sender.result()->code);
        TEST_ASSERT_TRUE(sender.result()->may_be_installed);
        TEST_ASSERT_EQUAL_UINT32(kXferBaseBaud, dash.Baud());
    }
}

/* After a failure the same sender starts again from ENTER_UPDATE, with a new seq. */
void test_a_second_attempt_after_a_failure_installs(void) {
    FakeDash dash;
    dash.drop_acks[kBlock] = 1000;
    dash.drop_acks[2 * kBlock] = 1000;
    FirmwareSender sender(dash, clock_now);
    const std::vector<uint8_t> image = make_image();

    TEST_ASSERT_TRUE(sender.Start(image, 16, kLayout));
    TEST_ASSERT_EQUAL(FirmwareUpdateResult::Code::kTooManyResends, run(sender, dash).code);

    dash.drop_acks.clear();
    TEST_ASSERT_TRUE(sender.Start(image, 17, kLayout));
    TEST_ASSERT_EQUAL_UINT32(0, sender.progress().acked);
    assert_installed(run(sender, dash), dash, image);
    TEST_ASSERT_EQUAL_INT(2, dash.enter_update_count);
}

void test_describe_xfer_status(void) {
    TEST_ASSERT_EQUAL_STRING("XFER_ERR_TIMEOUT: the dash received nothing for 3 s",
                             DescribeXferStatus(XFER_ERR_TIMEOUT, 0).c_str());
    const std::string flash = DescribeXferStatus(XFER_ERR_FLASH, 0x101);
    TEST_ASSERT_TRUE(flash.rfind("XFER_ERR_FLASH: ", 0) == 0);
    TEST_ASSERT_TRUE(flash.find("(esp_err 0x00000101)") != std::string::npos);
    TEST_ASSERT_TRUE(DescribeXferStatus(200, 0).rfind("status 200: ", 0) == 0);
    const std::string image = DescribeXferStatus(XFER_ERR_IMAGE, 0x1503);
    TEST_ASSERT_TRUE(image.rfind("XFER_ERR_IMAGE: ", 0) == 0);
    TEST_ASSERT_TRUE(image.find("idf.py flash") != std::string::npos);
    TEST_ASSERT_TRUE(image.find("(esp_err 0x00001503)") != std::string::npos);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_an_image_arrives_byte_equal);
    RUN_TEST(test_progress_never_decreases_and_ends_at_the_image_size);
    RUN_TEST(test_an_image_of_whole_blocks_arrives_byte_equal);
    RUN_TEST(test_a_transfer_at_115200_arrives_byte_equal);
    RUN_TEST(test_a_dropped_final_ack_resends_from_the_last_acknowledged_offset);
    RUN_TEST(test_two_dropped_acks_mid_transfer_resend_from_the_last_acknowledged_offset);
    RUN_TEST(test_a_crc32_mismatch_resends_from_the_last_acknowledged_offset);
    RUN_TEST(test_a_lost_data_chunk_is_resent_from_the_dash_gap_ack);
    RUN_TEST(test_five_resends_without_progress_abort_the_transfer);
    RUN_TEST(test_a_dash_that_never_answers_ready_fails_within_3_s);
    RUN_TEST(test_a_dash_that_never_switches_fails_with_the_link_back_at_its_first_baud);
    RUN_TEST(test_a_baud_the_dash_does_not_take_is_refused);
    RUN_TEST(test_a_dash_still_in_its_self_test_refuses_and_says_so);
    RUN_TEST(test_a_refused_image_writes_nothing);
    RUN_TEST(test_an_image_for_another_partition_layout_writes_nothing);
    RUN_TEST(test_a_layout_2_image_installs_on_a_layout_2_dash);
    RUN_TEST(test_a_pulled_cable_fails_with_its_reason);
    RUN_TEST(test_an_image_the_dash_rejects_reports_the_dash_status);
    RUN_TEST(test_cancel_mid_transfer_aborts_the_dash);
    RUN_TEST(test_an_update_that_ends_after_end_without_a_result_may_be_installed);
    RUN_TEST(test_a_second_attempt_after_a_failure_installs);
    RUN_TEST(test_describe_xfer_status);
    return UNITY_END();
}
