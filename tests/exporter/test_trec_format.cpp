/**
 * Host tests for the .trec recording format (libs/protocol/trec_format.h).
 *
 * The golden-byte cases pin the on-disk layout. The file cases write with the
 * exporter's Recorder and read back with trec_read_entry(), the reader
 * tools/telemetry_replay uses, under the system temp directory.
 */

#include <unity.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "recorder.h"
#include "trec_format.h"

namespace fs = std::filesystem;

static fs::path g_dir;

void setUp(void) {
    g_dir = fs::temp_directory_path() / "simracing_dash_test_trec_format";
    fs::remove_all(g_dir);
    fs::create_directories(g_dir);
}
void tearDown(void) { fs::remove_all(g_dir); }

/* ── Helpers ─────────────────────────────────────────────────────────────── */

static std::string path_of(const char* name) { return (g_dir / name).string(); }

static void write_bytes(const std::string& path, const std::vector<uint8_t>& bytes) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

static std::vector<uint8_t> read_bytes(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {});
}

/* A framed packet's worth of bytes; the format does not look inside. */
static std::vector<uint8_t> a_packet(uint8_t type, size_t length) {
    std::vector<uint8_t> packet(length);
    for (size_t i = 0; i < length; i++) packet[i] = static_cast<uint8_t>(type + i);
    return packet;
}

/* ── Layout ──────────────────────────────────────────────────────────────── */

static void test_file_header_bytes(void) {
    uint8_t header[TREC_FILE_HEADER_SIZE];
    trec_encode_file_header(header);
    const uint8_t expected[] = {'T', 'R', 'E', 'C', 1, 0, 0, 0};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, header, sizeof(expected));
    TEST_ASSERT_TRUE(trec_check_file_header(header));
}

static void test_entry_header_is_little_endian(void) {
    uint8_t header[TREC_ENTRY_HEADER_SIZE];
    trec_encode_entry_header(header, 0x12345678u, 0xABCD);
    const uint8_t expected[] = {0x78, 0x56, 0x34, 0x12, 0xCD, 0xAB};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, header, sizeof(expected));

    uint32_t ts_ms = 0;
    uint16_t len = 0;
    trec_decode_entry_header(header, &ts_ms, &len);
    TEST_ASSERT_EQUAL_HEX32(0x12345678u, ts_ms);
    TEST_ASSERT_EQUAL_HEX16(0xABCD, len);
}

static void test_file_header_rejects_bad_magic_and_version(void) {
    uint8_t header[TREC_FILE_HEADER_SIZE];
    trec_encode_file_header(header);
    header[0] = 'X';
    TEST_ASSERT_FALSE(trec_check_file_header(header));

    trec_encode_file_header(header);
    header[TREC_MAGIC_SIZE] = TREC_FORMAT_VERSION + 1;
    TEST_ASSERT_FALSE(trec_check_file_header(header));
}

/* ── Recorder → reader ───────────────────────────────────────────────────── */

static void test_recorder_round_trip(void) {
    const std::string path = path_of("round_trip.trec");
    const std::vector<std::vector<uint8_t>> packets = {
        a_packet(0x01, 20), a_packet(0x02, 1), a_packet(0x05, 54), a_packet(0xFE, 5)};
    {
        Recorder recorder(path.c_str());
        TEST_ASSERT_TRUE(recorder.isOpen());
        for (const auto& packet : packets) {
            TEST_ASSERT_TRUE(recorder.write(packet.data(), packet.size()));
        }
    }

    FILE* in = fopen(path.c_str(), "rb");
    TEST_ASSERT_NOT_NULL(in);
    TEST_ASSERT_TRUE(trec_read_file_header(in));

    uint8_t buf[256];
    uint32_t ts_ms = 0, prev_ts = 0;
    uint16_t len = 0;
    for (const auto& packet : packets) {
        TEST_ASSERT_EQUAL_INT(TREC_READ_OK, trec_read_entry(in, &ts_ms, buf, sizeof(buf), &len));
        TEST_ASSERT_EQUAL_UINT16(packet.size(), len);
        TEST_ASSERT_EQUAL_HEX8_ARRAY(packet.data(), buf, len);
        /* Real clock: only the order is certain. */
        TEST_ASSERT_GREATER_OR_EQUAL_UINT32(prev_ts, ts_ms);
        prev_ts = ts_ms;
    }
    TEST_ASSERT_EQUAL_INT(TREC_READ_END, trec_read_entry(in, &ts_ms, buf, sizeof(buf), &len));
    fclose(in);
}

static void test_recorder_rejects_empty_and_oversized_packets(void) {
    const std::string path = path_of("limits.trec");
    Recorder recorder(path.c_str());
    TEST_ASSERT_TRUE(recorder.isOpen());

    const std::vector<uint8_t> too_big(TREC_MAX_ENTRY_LEN + 1);
    TEST_ASSERT_FALSE(recorder.write(too_big.data(), 0));
    TEST_ASSERT_FALSE(recorder.write(too_big.data(), too_big.size()));
}

/* ── Damaged files ───────────────────────────────────────────────────────── */

static void test_truncated_entry_keeps_the_ones_before(void) {
    const std::string path = path_of("truncated.trec");
    {
        Recorder recorder(path.c_str());
        const auto first = a_packet(0x01, 10);
        const auto second = a_packet(0x02, 10);
        recorder.write(first.data(), first.size());
        recorder.write(second.data(), second.size());
    }
    std::vector<uint8_t> bytes = read_bytes(path);
    bytes.resize(bytes.size() - 4); /* cut the second payload short */
    write_bytes(path, bytes);

    FILE* in = fopen(path.c_str(), "rb");
    TEST_ASSERT_NOT_NULL(in);
    TEST_ASSERT_TRUE(trec_read_file_header(in));
    uint8_t buf[64];
    uint32_t ts_ms = 0;
    uint16_t len = 0;
    TEST_ASSERT_EQUAL_INT(TREC_READ_OK, trec_read_entry(in, &ts_ms, buf, sizeof(buf), &len));
    TEST_ASSERT_EQUAL_INT(TREC_READ_CORRUPT, trec_read_entry(in, &ts_ms, buf, sizeof(buf), &len));
    fclose(in);
}

static void test_truncated_entry_header_and_zero_length_are_corrupt(void) {
    uint8_t file_header[TREC_FILE_HEADER_SIZE];
    trec_encode_file_header(file_header);
    std::vector<uint8_t> bytes(file_header, file_header + sizeof(file_header));
    bytes.insert(bytes.end(), {0x01, 0x00, 0x00}); /* half an entry header */
    const std::string half = path_of("half_header.trec");
    write_bytes(half, bytes);

    uint8_t entry_header[TREC_ENTRY_HEADER_SIZE];
    trec_encode_entry_header(entry_header, 10, 0);
    bytes.resize(sizeof(file_header));
    bytes.insert(bytes.end(), entry_header, entry_header + sizeof(entry_header));
    const std::string zero = path_of("zero_length.trec");
    write_bytes(zero, bytes);

    uint8_t buf[64];
    uint32_t ts_ms = 0;
    uint16_t len = 0;
    for (const std::string& path : {half, zero}) {
        FILE* in = fopen(path.c_str(), "rb");
        TEST_ASSERT_NOT_NULL(in);
        TEST_ASSERT_TRUE(trec_read_file_header(in));
        TEST_ASSERT_EQUAL_INT(TREC_READ_CORRUPT, trec_read_entry(in, &ts_ms, buf, sizeof(buf), &len));
        fclose(in);
    }
}

static void test_entry_larger_than_buffer_is_too_long(void) {
    const std::string path = path_of("too_long.trec");
    {
        Recorder recorder(path.c_str());
        const auto packet = a_packet(0x01, 100);
        recorder.write(packet.data(), packet.size());
    }

    FILE* in = fopen(path.c_str(), "rb");
    TEST_ASSERT_NOT_NULL(in);
    TEST_ASSERT_TRUE(trec_read_file_header(in));
    uint8_t buf[64];
    uint32_t ts_ms = 0;
    uint16_t len = 0;
    TEST_ASSERT_EQUAL_INT(TREC_READ_TOO_LONG, trec_read_entry(in, &ts_ms, buf, sizeof(buf), &len));
    TEST_ASSERT_EQUAL_UINT16(100, len);
    fclose(in);
}

static void test_short_or_foreign_file_header_is_rejected(void) {
    const std::string short_path = path_of("short.trec");
    write_bytes(short_path, {'T', 'R', 'E'});
    const std::string foreign_path = path_of("foreign.trec");
    write_bytes(foreign_path, {'R', 'I', 'F', 'F', 1, 0, 0, 0});

    for (const std::string& path : {short_path, foreign_path}) {
        FILE* in = fopen(path.c_str(), "rb");
        TEST_ASSERT_NOT_NULL(in);
        TEST_ASSERT_FALSE(trec_read_file_header(in));
        fclose(in);
    }
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_file_header_bytes);
    RUN_TEST(test_entry_header_is_little_endian);
    RUN_TEST(test_file_header_rejects_bad_magic_and_version);
    RUN_TEST(test_recorder_round_trip);
    RUN_TEST(test_recorder_rejects_empty_and_oversized_packets);
    RUN_TEST(test_truncated_entry_keeps_the_ones_before);
    RUN_TEST(test_truncated_entry_header_and_zero_length_are_corrupt);
    RUN_TEST(test_entry_larger_than_buffer_is_too_long);
    RUN_TEST(test_short_or_foreign_file_header_is_rejected);
    return UNITY_END();
}
