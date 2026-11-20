// DashStreamReader (#122): the dash's UART0 carries its ESP_LOG text and its
// frames on one wire. The reader splits that stream into CRC-checked frames
// and log lines. Frames are built with the same telemetry_frame_build() the
// firmware sends them with.

#include <unity.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <variant>
#include <vector>

#include "dash_stream_reader.h"
#include "telemetry_protocol.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

using Bytes = std::vector<uint8_t>;

Bytes Text(const std::string& s) { return Bytes(s.begin(), s.end()); }

Bytes Frame(uint8_t type, const Bytes& payload) {
    Bytes out(TELEMETRY_MAX_FRAME_SIZE);
    const size_t n = telemetry_frame_build(type, payload.data(), static_cast<uint8_t>(payload.size()), out.data(),
                                           out.size());
    out.resize(n);
    return out;
}

Bytes DeviceInfoFrame(const char* version) {
    telemetry_device_info_t info{};
    info.proto_major = TELEM_PROTOCOL_MAJOR;
    info.proto_minor = TELEM_PROTOCOL_MINOR;
    std::strncpy(info.fw_version, version, sizeof(info.fw_version) - 1);
    const auto* p = reinterpret_cast<const uint8_t*>(&info);
    return Frame(TELEM_PKT_DEVICE_INFO, Bytes(p, p + sizeof(info)));
}

Bytes Concat(std::initializer_list<Bytes> parts) {
    Bytes out;
    for (const Bytes& part : parts) out.insert(out.end(), part.begin(), part.end());
    return out;
}

std::vector<DashStreamEvent> FeedAll(DashStreamReader& reader, const Bytes& bytes) {
    return reader.Feed(bytes.data(), bytes.size());
}

const DashLogLine& AsLine(const DashStreamEvent& e) {
    TEST_ASSERT_TRUE_MESSAGE(std::holds_alternative<DashLogLine>(e), "expected a log line");
    return std::get<DashLogLine>(e);
}

const DashFrame& AsFrame(const DashStreamEvent& e) {
    TEST_ASSERT_TRUE_MESSAGE(std::holds_alternative<DashFrame>(e), "expected a frame");
    return std::get<DashFrame>(e);
}

}  // namespace

// ── Acceptance criteria ──────────────────────────────────────────────────

void test_frame_between_log_lines(void) {
    DashStreamReader reader;
    const Bytes frame = DeviceInfoFrame("1.2.3");
    const auto events = FeedAll(reader, Concat({Text("I (100) MAIN: before\r\n"), frame, Text("I (101) MAIN: after\n")}));

    TEST_ASSERT_EQUAL_size_t(3, events.size());
    TEST_ASSERT_EQUAL_STRING("I (100) MAIN: before", AsLine(events[0]).text.c_str());
    const DashFrame& f = AsFrame(events[1]);
    TEST_ASSERT_EQUAL_HEX8(TELEM_PKT_DEVICE_INFO, f.type);
    TEST_ASSERT_EQUAL_size_t(sizeof(telemetry_device_info_t), f.payload.size());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&frame[TELEMETRY_HEADER_SIZE], f.payload.data(), f.payload.size());
    TEST_ASSERT_EQUAL_STRING("I (101) MAIN: after", AsLine(events[2]).text.c_str());
    TEST_ASSERT_EQUAL_UINT32(0, reader.crc_errors());
}

void test_frame_split_across_two_reads(void) {
    DashStreamReader reader;
    const Bytes frame = DeviceInfoFrame("1.2.3");
    for (size_t cut = 1; cut < frame.size(); cut++) {
        const auto first = reader.Feed(frame.data(), cut);
        TEST_ASSERT_EQUAL_size_t(0, first.size());
        const auto second = reader.Feed(frame.data() + cut, frame.size() - cut);
        TEST_ASSERT_EQUAL_size_t(1, second.size());
        TEST_ASSERT_EQUAL_HEX8(TELEM_PKT_DEVICE_INFO, AsFrame(second[0]).type);
    }
    TEST_ASSERT_EQUAL_UINT32(0, reader.crc_errors());
}

void test_bad_crc_is_dropped_and_the_next_frame_is_read(void) {
    DashStreamReader reader;
    Bytes bad = DeviceInfoFrame("bad");
    bad.back() ^= 0xFF;
    const auto events = FeedAll(reader, Concat({bad, DeviceInfoFrame("good"), Text("I (5) X: still text\n")}));

    TEST_ASSERT_EQUAL_size_t(2, events.size());
    const DashFrame& f = AsFrame(events[0]);
    TEST_ASSERT_EQUAL_STRING("good", reinterpret_cast<const char*>(&f.payload[offsetof(telemetry_device_info_t,
                                                                                         fw_version)]));
    TEST_ASSERT_EQUAL_STRING("I (5) X: still text", AsLine(events[1]).text.c_str());
    TEST_ASSERT_EQUAL_UINT32(1, reader.crc_errors());
}

void test_log_text_containing_the_start_bytes_stays_text(void) {
    DashStreamReader reader;
    // A log line that prints raw bytes: AA 55 then what could pass for TYPE and LEN.
    const Bytes line = Concat({Text("I (7) HEX: "), Bytes{0xAA, 0x55, 0x20, 0x02, 0x00}, Text(" done\n")});
    const auto events = FeedAll(reader, Concat({line, DeviceInfoFrame("1.0.0")}));

    TEST_ASSERT_EQUAL_size_t(2, events.size());
    const std::string expected = std::string("I (7) HEX: \xAA\x55\x20\x02", 15) + std::string(1, '\0') + " done";
    TEST_ASSERT_EQUAL_size_t(expected.size(), AsLine(events[0]).text.size());
    TEST_ASSERT_TRUE(expected == AsLine(events[0]).text);
    TEST_ASSERT_EQUAL_HEX8(TELEM_PKT_DEVICE_INFO, AsFrame(events[1]).type);
    TEST_ASSERT_EQUAL_UINT32(0, reader.crc_errors());
}

// ── Lines ─────────────────────────────────────────────────────────────────

void test_line_split_across_reads(void) {
    DashStreamReader reader;
    TEST_ASSERT_EQUAL_size_t(0, FeedAll(reader, Text("I (1) A: hel")).size());
    const auto events = FeedAll(reader, Text("lo\r\nI (2) A: wor"));
    TEST_ASSERT_EQUAL_size_t(1, events.size());
    TEST_ASSERT_EQUAL_STRING("I (1) A: hello", AsLine(events[0]).text.c_str());
}

void test_empty_lines_are_skipped(void) {
    DashStreamReader reader;
    const auto events = FeedAll(reader, Text("\r\n\nI (1) A: x\n\n"));
    TEST_ASSERT_EQUAL_size_t(1, events.size());
    TEST_ASSERT_EQUAL_STRING("I (1) A: x", AsLine(events[0]).text.c_str());
}

void test_overlong_line_is_emitted_in_pieces(void) {
    DashStreamReader reader;
    const std::string longer(kDashLogLineMax + 10, 'x');
    const auto events = FeedAll(reader, Text(longer + "\n"));
    TEST_ASSERT_EQUAL_size_t(2, events.size());
    TEST_ASSERT_EQUAL_size_t(kDashLogLineMax, AsLine(events[0]).text.size());
    TEST_ASSERT_EQUAL_size_t(10, AsLine(events[1]).text.size());
}

// ── What is not a frame ──────────────────────────────────────────────────

void test_host_to_dash_type_is_text(void) {
    DashStreamReader reader;
    // A heartbeat (0xFE would pass) — use a host -> dash type below 0x20.
    const Bytes frame = Frame(TELEM_PKT_SYSTEM, Bytes{SYS_CMD_NOP, 1});
    const auto events = FeedAll(reader, Concat({frame, Text("\n"), DeviceInfoFrame("1.0.0")}));

    TEST_ASSERT_EQUAL_size_t(2, events.size());
    TEST_ASSERT_EQUAL_size_t(frame.size(), AsLine(events[0]).text.size());
    TEST_ASSERT_EQUAL_HEX8(TELEM_PKT_DEVICE_INFO, AsFrame(events[1]).type);
    TEST_ASSERT_EQUAL_UINT32(0, reader.crc_errors());
}

void test_oversized_length_is_text(void) {
    DashStreamReader reader;
    const Bytes junk{0xAA, 0x55, 0x20, TELEMETRY_MAX_PAYLOAD + 1, 'a', 'b'};
    const auto events = FeedAll(reader, Concat({junk, Text("\n"), DeviceInfoFrame("1.0.0")}));

    TEST_ASSERT_EQUAL_size_t(2, events.size());
    TEST_ASSERT_EQUAL_size_t(junk.size(), AsLine(events[0]).text.size());
    TEST_ASSERT_EQUAL_HEX8(TELEM_PKT_DEVICE_INFO, AsFrame(events[1]).type);
}

void test_lone_start_byte_is_text(void) {
    DashStreamReader reader;
    const auto events = FeedAll(reader, Concat({Bytes{0xAA}, Text("bc\n")}));
    TEST_ASSERT_EQUAL_size_t(1, events.size());
    TEST_ASSERT_TRUE(std::string("\xAA" "bc") == AsLine(events[0]).text);
}

void test_back_to_back_frames(void) {
    DashStreamReader reader;
    const auto events = FeedAll(reader, Concat({DeviceInfoFrame("a"), DeviceInfoFrame("b"), Frame(0x21, {})}));
    TEST_ASSERT_EQUAL_size_t(3, events.size());
    TEST_ASSERT_EQUAL_HEX8(0x21, AsFrame(events[2]).type);
    TEST_ASSERT_EQUAL_size_t(0, AsFrame(events[2]).payload.size());
}

void test_reset_drops_a_partial_frame_and_line(void) {
    DashStreamReader reader;
    const Bytes frame = DeviceInfoFrame("1.0.0");
    reader.Feed(frame.data(), 10);
    reader.Reset();
    const auto events = FeedAll(reader, Concat({DeviceInfoFrame("2.0.0")}));
    TEST_ASSERT_EQUAL_size_t(1, events.size());
    TEST_ASSERT_EQUAL_HEX8(TELEM_PKT_DEVICE_INFO, AsFrame(events[0]).type);

    FeedAll(reader, Text("half a li"));
    reader.Reset();
    const auto after = FeedAll(reader, Text("ne\n"));
    TEST_ASSERT_EQUAL_STRING("ne", AsLine(after[0]).text.c_str());
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_frame_between_log_lines);
    RUN_TEST(test_frame_split_across_two_reads);
    RUN_TEST(test_bad_crc_is_dropped_and_the_next_frame_is_read);
    RUN_TEST(test_log_text_containing_the_start_bytes_stays_text);
    RUN_TEST(test_line_split_across_reads);
    RUN_TEST(test_empty_lines_are_skipped);
    RUN_TEST(test_overlong_line_is_emitted_in_pieces);
    RUN_TEST(test_host_to_dash_type_is_text);
    RUN_TEST(test_oversized_length_is_text);
    RUN_TEST(test_lone_start_byte_is_text);
    RUN_TEST(test_back_to_back_frames);
    RUN_TEST(test_reset_drops_a_partial_frame_and_line);
    return UNITY_END();
}
