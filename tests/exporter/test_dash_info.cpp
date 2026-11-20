// The exporter's view of the dash (#122): DEVICE_INFO parsed, the status line
// it prints, and when it prints it (once per change, "unknown" after 2 s).

#include <unity.h>

#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include "dash_info.h"
#include "telemetry_protocol.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

telemetry_device_info_t Info(const char* version, uint8_t minor = 0) {
    telemetry_device_info_t info{};
    info.proto_major = 1;
    info.proto_minor = minor;
    info.skin_schema = 1;
    info.layout = TELEM_DEVINFO_LAYOUT_AB_OTA;
    info.running_slot = 1;
    info.flags = TELEM_DEVINFO_FLAG_ROLLED_BACK;
    std::strncpy(info.fw_version, version, sizeof(info.fw_version) - 1);
    return info;
}

std::vector<uint8_t> Bytes(const telemetry_device_info_t& info) {
    const auto* p = reinterpret_cast<const uint8_t*>(&info);
    return std::vector<uint8_t>(p, p + sizeof(info));
}

DashDeviceInfo Parsed(const char* version, uint8_t minor = 0) {
    const auto bytes = Bytes(Info(version, minor));
    const auto parsed = ParseDeviceInfo(bytes.data(), bytes.size());
    TEST_ASSERT_TRUE(parsed.has_value());
    return *parsed;
}

void TickN(DashInfoTracker& tracker, int n) {
    for (int i = 0; i < n; i++) {
        TEST_ASSERT_FALSE_MESSAGE(tracker.Tick().has_value(), "no message before the timeout");
    }
}

}  // namespace

// ── ParseDeviceInfo ──────────────────────────────────────────────────────

void test_parse_reads_every_field(void) {
    const DashDeviceInfo info = Parsed("1.4.0", 2);
    TEST_ASSERT_EQUAL_UINT8(1, info.proto_major);
    TEST_ASSERT_EQUAL_UINT8(2, info.proto_minor);
    TEST_ASSERT_EQUAL_UINT8(1, info.skin_schema);
    TEST_ASSERT_EQUAL_UINT8(TELEM_DEVINFO_LAYOUT_AB_OTA, info.layout);
    TEST_ASSERT_EQUAL_UINT8(1, info.running_slot);
    TEST_ASSERT_EQUAL_HEX8(TELEM_DEVINFO_FLAG_ROLLED_BACK, info.flags);
    TEST_ASSERT_EQUAL_STRING("1.4.0", info.fw_version.c_str());
}

void test_parse_ignores_what_a_newer_minor_appends(void) {
    auto bytes = Bytes(Info("2.0.0", 3));
    bytes.push_back(0x99);
    bytes.push_back(0x98);
    const auto parsed = ParseDeviceInfo(bytes.data(), bytes.size());
    TEST_ASSERT_TRUE(parsed.has_value());
    TEST_ASSERT_EQUAL_STRING("2.0.0", parsed->fw_version.c_str());
}

void test_parse_rejects_a_short_payload(void) {
    const auto bytes = Bytes(Info("1.0.0"));
    TEST_ASSERT_FALSE(ParseDeviceInfo(bytes.data(), bytes.size() - 1).has_value());
    TEST_ASSERT_FALSE(ParseDeviceInfo(nullptr, 0).has_value());
}

void test_parse_version_without_terminator_stops_at_32_bytes(void) {
    telemetry_device_info_t info = Info("");
    std::memset(info.fw_version, 'v', sizeof(info.fw_version));
    const auto bytes = Bytes(info);
    const auto parsed = ParseDeviceInfo(bytes.data(), bytes.size());
    TEST_ASSERT_TRUE(parsed.has_value());
    TEST_ASSERT_EQUAL_size_t(32, parsed->fw_version.size());
}

// ── Text ─────────────────────────────────────────────────────────────────

void test_format(void) {
    TEST_ASSERT_EQUAL_STRING("dash: fw 1.4.0, protocol 1.2", FormatDashInfo(Parsed("1.4.0", 2)).c_str());
    TEST_ASSERT_EQUAL_STRING("dash: unknown (pre-1.0)", kDashUnknownText);
}

// ── DashInfoTracker ──────────────────────────────────────────────────────

void test_nothing_before_the_port_opens(void) {
    DashInfoTracker tracker;
    TickN(tracker, kDashInfoTimeoutTicks * 2);
    TEST_ASSERT_EQUAL_STRING("", tracker.Status().c_str());
}

void test_reply_is_announced_once(void) {
    DashInfoTracker tracker;
    tracker.OnPortOpened();
    TickN(tracker, 10);
    const auto first = tracker.OnDeviceInfo(Parsed("1.4.0"));
    TEST_ASSERT_TRUE(first.has_value());
    TEST_ASSERT_EQUAL_STRING("dash: fw 1.4.0, protocol 1.0", first->c_str());
    // The boot DEVICE_INFO and the GET_INFO reply: the same, announced once.
    TEST_ASSERT_FALSE(tracker.OnDeviceInfo(Parsed("1.4.0")).has_value());
    TickN(tracker, kDashInfoTimeoutTicks * 2);  // answered: no timeout later
    TEST_ASSERT_EQUAL_STRING("dash: fw 1.4.0, protocol 1.0", tracker.Status().c_str());
}

void test_no_reply_within_2_s_is_unknown_once(void) {
    DashInfoTracker tracker;
    tracker.OnPortOpened();
    TEST_ASSERT_EQUAL_STRING("", tracker.Status().c_str());  // still waiting
    TickN(tracker, kDashInfoTimeoutTicks - 1);
    const auto timeout = tracker.Tick();
    TEST_ASSERT_TRUE(timeout.has_value());
    TEST_ASSERT_EQUAL_STRING("dash: unknown (pre-1.0)", timeout->c_str());
    TickN(tracker, kDashInfoTimeoutTicks * 2);
    TEST_ASSERT_EQUAL_STRING("dash: unknown (pre-1.0)", tracker.Status().c_str());
}

void test_timeout_is_about_2_s_of_session_ticks(void) {
    TEST_ASSERT_INT_WITHIN(1, 2000 / 16, kDashInfoTimeoutTicks);
}

void test_late_reply_after_unknown_is_announced(void) {
    DashInfoTracker tracker;
    tracker.OnPortOpened();
    TickN(tracker, kDashInfoTimeoutTicks - 1);
    TEST_ASSERT_TRUE(tracker.Tick().has_value());
    const auto late = tracker.OnDeviceInfo(Parsed("1.4.0"));
    TEST_ASSERT_TRUE(late.has_value());
    TEST_ASSERT_EQUAL_STRING("dash: fw 1.4.0, protocol 1.0", late->c_str());
}

void test_changed_info_is_announced_again(void) {
    DashInfoTracker tracker;
    tracker.OnPortOpened();
    TEST_ASSERT_TRUE(tracker.OnDeviceInfo(Parsed("1.4.0")).has_value());
    const auto updated = tracker.OnDeviceInfo(Parsed("1.5.0"));  // the dash rebooted into an update
    TEST_ASSERT_TRUE(updated.has_value());
    TEST_ASSERT_EQUAL_STRING("dash: fw 1.5.0, protocol 1.0", updated->c_str());
}

void test_reopen_waits_and_announces_again(void) {
    DashInfoTracker tracker;
    tracker.OnPortOpened();
    TEST_ASSERT_TRUE(tracker.OnDeviceInfo(Parsed("1.4.0")).has_value());

    tracker.OnPortOpened();
    TEST_ASSERT_EQUAL_STRING("", tracker.Status().c_str());
    TEST_ASSERT_TRUE(tracker.OnDeviceInfo(Parsed("1.4.0")).has_value());

    tracker.OnPortOpened();
    TickN(tracker, kDashInfoTimeoutTicks - 1);
    TEST_ASSERT_TRUE(tracker.Tick().has_value());
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_parse_reads_every_field);
    RUN_TEST(test_parse_ignores_what_a_newer_minor_appends);
    RUN_TEST(test_parse_rejects_a_short_payload);
    RUN_TEST(test_parse_version_without_terminator_stops_at_32_bytes);
    RUN_TEST(test_format);
    RUN_TEST(test_nothing_before_the_port_opens);
    RUN_TEST(test_reply_is_announced_once);
    RUN_TEST(test_no_reply_within_2_s_is_unknown_once);
    RUN_TEST(test_timeout_is_about_2_s_of_session_ticks);
    RUN_TEST(test_late_reply_after_unknown_is_announced);
    RUN_TEST(test_changed_info_is_announced_again);
    RUN_TEST(test_reopen_waits_and_announces_again);
    return UNITY_END();
}
