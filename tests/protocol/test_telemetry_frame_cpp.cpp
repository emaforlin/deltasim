// telemetry_protocol.h as the exporter sees it: C++20. The exporter builds and
// reads frames with the same inline helpers, so they have to compile and agree here.

#include <unity.h>

#include <array>
#include <cstdint>
#include <cstring>

#include "telemetry_protocol.h"

void setUp(void) {}
void tearDown(void) {}

void test_device_info_size_in_cpp(void) {
    static_assert(sizeof(telemetry_device_info_t) == 38);
    TEST_ASSERT_EQUAL_INT(1, TELEM_PROTOCOL_MAJOR);
    TEST_ASSERT_EQUAL_INT(0, TELEM_PROTOCOL_MINOR);
}

void test_frame_build_in_cpp(void) {
    telemetry_device_info_t info{};
    info.proto_major = TELEM_PROTOCOL_MAJOR;
    std::strncpy(info.fw_version, "0.0.0-abc1234", sizeof(info.fw_version));
    std::array<uint8_t, TELEMETRY_MAX_FRAME_SIZE> out{};

    const size_t n = telemetry_frame_build(TELEM_PKT_DEVICE_INFO, &info, sizeof(info), out.data(), out.size());

    TEST_ASSERT_EQUAL_size_t(TELEMETRY_HEADER_SIZE + sizeof(info) + TELEMETRY_CRC_SIZE, n);
    TEST_ASSERT_EQUAL_HEX8(TELEM_PKT_DEVICE_INFO, out[2]);
    TEST_ASSERT_EQUAL_HEX8(telemetry_crc8(&out[2], static_cast<uint8_t>(2 + sizeof(info))), out[n - 1]);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_device_info_size_in_cpp);
    RUN_TEST(test_frame_build_in_cpp);
    return UNITY_END();
}
