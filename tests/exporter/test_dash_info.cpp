// The exporter's view of the dash (#122): DEVICE_INFO parsed, the status line
// it prints, and when it prints it (once per change, "unknown" after 2 s).

#include <unity.h>

#include <chrono>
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

constexpr uint8_t kMac[TELEM_DEVINFO_MAC_LEN] = {0xdc, 0xb4, 0xd9, 0x26, 0x90, 0x78};

telemetry_device_info_t Info(const char* version, uint8_t minor = 0) {
    telemetry_device_info_t info{};
    info.proto_major = 1;
    info.proto_minor = minor;
    info.skin_schema = 1;
    info.layout = TELEM_DEVINFO_LAYOUT_AB_OTA;
    info.running_slot = 1;
    info.flags = TELEM_DEVINFO_FLAG_ROLLED_BACK;
    std::strncpy(info.fw_version, version, sizeof(info.fw_version) - 1);
    info.license_state = TELEM_LICENSE_VALID;
    std::memcpy(info.mac, kMac, sizeof(info.mac));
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
    TEST_ASSERT_EQUAL_UINT8(TELEM_LICENSE_VALID, info.license_state);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(kMac, info.mac.data(), info.mac.size());
}

// The first `len` bytes of a full payload: every old field read, no identity.
static void CheckNoIdentity(size_t len) {
    const auto bytes = Bytes(Info("1.4.0", 1));
    const auto parsed = ParseDeviceInfo(bytes.data(), len);
    TEST_ASSERT_TRUE(parsed.has_value());
    TEST_ASSERT_EQUAL_UINT8(1, parsed->proto_major);
    TEST_ASSERT_EQUAL_UINT8(1, parsed->proto_minor);
    TEST_ASSERT_EQUAL_UINT8(1, parsed->skin_schema);
    TEST_ASSERT_EQUAL_UINT8(TELEM_DEVINFO_LAYOUT_AB_OTA, parsed->layout);
    TEST_ASSERT_EQUAL_UINT8(1, parsed->running_slot);
    TEST_ASSERT_EQUAL_HEX8(TELEM_DEVINFO_FLAG_ROLLED_BACK, parsed->flags);
    TEST_ASSERT_EQUAL_STRING("1.4.0", parsed->fw_version.c_str());
    TEST_ASSERT_EQUAL_UINT8(TELEM_LICENSE_UNKNOWN, parsed->license_state);
    const uint8_t no_mac[TELEM_DEVINFO_MAC_LEN] = {0};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(no_mac, parsed->mac.data(), parsed->mac.size());
}

void test_parse_a_pre_1_2_payload_reads_the_licence_as_unknown(void) { CheckNoIdentity(TELEM_DEVINFO_MIN_PAYLOAD); }

void test_parse_a_payload_between_layouts_reads_no_identity(void) { CheckNoIdentity(sizeof(telemetry_device_info_t) - 1); }

// What an exporter built before 1.2 reads of a 1.2 payload.
void test_old_fields_are_the_first_38_bytes(void) {
    const auto bytes = Bytes(Info("1.4.0", 2));
    const auto full = ParseDeviceInfo(bytes.data(), bytes.size());
    const auto prefix = ParseDeviceInfo(bytes.data(), TELEM_DEVINFO_MIN_PAYLOAD);
    TEST_ASSERT_TRUE(full.has_value());
    TEST_ASSERT_TRUE(prefix.has_value());
    DashDeviceInfo old_fields = *full;
    old_fields.license_state = TELEM_LICENSE_UNKNOWN;
    old_fields.mac = {};
    TEST_ASSERT_TRUE(old_fields == *prefix);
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
    TEST_ASSERT_FALSE(ParseDeviceInfo(bytes.data(), TELEM_DEVINFO_MIN_PAYLOAD - 1).has_value());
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
    TEST_ASSERT_EQUAL_STRING("dash: fw 1.4.0, protocol 1.2, licence valid", FormatDashInfo(Parsed("1.4.0", 2)).c_str());
    TEST_ASSERT_EQUAL_STRING("dash: unknown (pre-1.0)", kDashUnknownText);
}

void test_license_names(void) {
    const char* const names[] = {"unknown",       "valid",        "missing",       "bad_length",    "unknown_version",
                                 "unknown_key",   "bad_signature", "wrong_device", "verify_error", "storage_error"};
    for (uint8_t i = 0; i < 10; i++) {
        TEST_ASSERT_EQUAL_STRING(names[i], DashLicenseName(i));
    }
    TEST_ASSERT_EQUAL_STRING("unknown", DashLicenseName(10));
    TEST_ASSERT_EQUAL_STRING("unknown", DashLicenseName(255));
}

void test_format_before_1_2_shows_the_licence_as_unknown(void) {
    const auto bytes = Bytes(Info("1.4.0", 1));
    const auto parsed = ParseDeviceInfo(bytes.data(), TELEM_DEVINFO_MIN_PAYLOAD);
    TEST_ASSERT_TRUE(parsed.has_value());
    TEST_ASSERT_EQUAL_STRING("dash: fw 1.4.0, protocol 1.1, licence unknown", FormatDashInfo(*parsed).c_str());
}

// ── InstallWatch (#125) ──────────────────────────────────────────────────

namespace {

using Ms = std::chrono::milliseconds;

constexpr Ms kOkAt{5000};  // when RESULT OK arrived

DashDeviceInfo Booted(const char* version, uint8_t slot, uint8_t flags) {
    DashDeviceInfo info = Parsed(version, 1);
    info.running_slot = slot;
    info.flags = flags;
    return info;
}

}  // namespace

void test_install_is_reported_only_after_the_self_test(void) {
    InstallWatch watch;
    watch.Start(kOkAt);
    // The boot announcement and every answer before the verdict, 10 s after boot.
    for (int i = 0; i < 3; i++) {
        TEST_ASSERT_FALSE(watch.OnDeviceInfo(Booted("v1.1.0", 1, TELEM_DEVINFO_FLAG_PENDING_VERIFY)).has_value());
        TEST_ASSERT_TRUE(watch.Active());
    }
    const auto report = watch.OnDeviceInfo(Booted("v1.1.0", 1, 0));
    TEST_ASSERT_TRUE(report.has_value());
    TEST_ASSERT_TRUE(report->installed);
    TEST_ASSERT_EQUAL_STRING("installed v1.1.0 on ota_1", report->message.c_str());
    // Once: neither a later DEVICE_INFO nor the deadline reports again.
    TEST_ASSERT_FALSE(watch.Active());
    TEST_ASSERT_FALSE(watch.OnDeviceInfo(Booted("v1.1.0", 1, 0)).has_value());
    TEST_ASSERT_FALSE(watch.Tick(kOkAt + kInstallVerdictTimeout).has_value());
}

void test_pending_verify_is_no_verdict_even_with_the_rollback_flag(void) {
    InstallWatch watch;
    watch.Start(kOkAt);
    const uint8_t both = TELEM_DEVINFO_FLAG_PENDING_VERIFY | TELEM_DEVINFO_FLAG_ROLLED_BACK;
    TEST_ASSERT_FALSE(watch.OnDeviceInfo(Booted("v1.1.0", 1, both)).has_value());
    TEST_ASSERT_TRUE(watch.Active());
}

// The new image announces itself, fails its self-test, and the old one boots.
void test_a_failed_self_test_is_reported_as_a_rollback(void) {
    InstallWatch watch;
    watch.Start(kOkAt);
    TEST_ASSERT_FALSE(watch.OnDeviceInfo(Booted("v1.1.0", 1, TELEM_DEVINFO_FLAG_PENDING_VERIFY)).has_value());
    const auto report = watch.OnDeviceInfo(Booted("v1.0.2", 0, TELEM_DEVINFO_FLAG_ROLLED_BACK));
    TEST_ASSERT_TRUE(report.has_value());
    TEST_ASSERT_FALSE(report->installed);
    TEST_ASSERT_EQUAL_STRING("rolled back to v1.0.2", report->message.c_str());
    TEST_ASSERT_FALSE(watch.Active());
}

void test_install_watch_gives_up_after_30_s(void) {
    InstallWatch silent;
    silent.Start(kOkAt);
    TEST_ASSERT_FALSE(silent.Tick(kOkAt + Ms(29999)).has_value());
    const auto nothing = silent.Tick(kOkAt + Ms(30000));
    TEST_ASSERT_TRUE(nothing.has_value());
    TEST_ASSERT_FALSE(nothing->installed);
    TEST_ASSERT_EQUAL_STRING("no DEVICE_INFO within 30 s of the reboot; what the dash runs is unknown",
                             nothing->message.c_str());
    TEST_ASSERT_FALSE(silent.Tick(kOkAt + Ms(40000)).has_value());  // once

    InstallWatch pending;
    pending.Start(kOkAt);
    TEST_ASSERT_FALSE(pending.OnDeviceInfo(Booted("v1.1.0", 1, TELEM_DEVINFO_FLAG_PENDING_VERIFY)).has_value());
    const auto no_verdict = pending.Tick(kOkAt + Ms(30000));
    TEST_ASSERT_TRUE(no_verdict.has_value());
    TEST_ASSERT_FALSE(no_verdict->installed);
    TEST_ASSERT_EQUAL_STRING(
        "no self-test verdict within 30 s of the reboot: the dash last reported v1.1.0, still pending, and may yet "
        "roll back",
        no_verdict->message.c_str());
}

// A passed self-test sends nothing by itself, so the questions must go on after
// the first answer.
void test_install_watch_asks_every_5_s_until_the_verdict(void) {
    InstallWatch watch;
    TEST_ASSERT_FALSE(watch.TakeAskDue(kOkAt));  // not started
    watch.Start(kOkAt);
    TEST_ASSERT_FALSE(watch.TakeAskDue(kOkAt + Ms(4999)));
    TEST_ASSERT_TRUE(watch.TakeAskDue(kOkAt + Ms(5000)));
    TEST_ASSERT_FALSE(watch.TakeAskDue(kOkAt + Ms(5016)));
    TEST_ASSERT_FALSE(watch.OnDeviceInfo(Booted("v1.1.0", 1, TELEM_DEVINFO_FLAG_PENDING_VERIFY)).has_value());
    TEST_ASSERT_TRUE(watch.TakeAskDue(kOkAt + Ms(10000)));
    TEST_ASSERT_TRUE(watch.OnDeviceInfo(Booted("v1.1.0", 1, 0)).has_value());
    TEST_ASSERT_FALSE(watch.TakeAskDue(kOkAt + Ms(15000)));
}

void test_device_info_outside_an_update_is_no_report(void) {
    InstallWatch watch;
    TEST_ASSERT_FALSE(watch.OnDeviceInfo(Booted("v1.1.0", 1, 0)).has_value());
    watch.Start(kOkAt);
    watch.Stop();
    TEST_ASSERT_FALSE(watch.OnDeviceInfo(Booted("v1.1.0", 1, 0)).has_value());
    TEST_ASSERT_FALSE(watch.Tick(kOkAt + kInstallVerdictTimeout).has_value());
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
    TEST_ASSERT_EQUAL_STRING("dash: fw 1.4.0, protocol 1.0, licence valid", first->c_str());
    // The boot DEVICE_INFO and the GET_INFO reply: the same, announced once.
    TEST_ASSERT_FALSE(tracker.OnDeviceInfo(Parsed("1.4.0")).has_value());
    TickN(tracker, kDashInfoTimeoutTicks * 2);  // answered: no timeout later
    TEST_ASSERT_EQUAL_STRING("dash: fw 1.4.0, protocol 1.0, licence valid", tracker.Status().c_str());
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
    TEST_ASSERT_EQUAL_STRING("dash: fw 1.4.0, protocol 1.0, licence valid", late->c_str());
}

void test_changed_info_is_announced_again(void) {
    DashInfoTracker tracker;
    tracker.OnPortOpened();
    TEST_ASSERT_TRUE(tracker.OnDeviceInfo(Parsed("1.4.0")).has_value());
    const auto updated = tracker.OnDeviceInfo(Parsed("1.5.0"));  // the dash rebooted into an update
    TEST_ASSERT_TRUE(updated.has_value());
    TEST_ASSERT_EQUAL_STRING("dash: fw 1.5.0, protocol 1.0, licence valid", updated->c_str());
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

// What update-fw checks an image's partition layout against (#157).
void test_info_is_the_last_device_info_since_the_port_opened(void) {
    DashInfoTracker tracker;
    TEST_ASSERT_FALSE(tracker.Info().has_value());
    tracker.OnPortOpened();
    TEST_ASSERT_FALSE(tracker.Info().has_value());
    tracker.OnDeviceInfo(Parsed("1.4.0"));
    TEST_ASSERT_TRUE(tracker.Info().has_value());
    TEST_ASSERT_EQUAL_UINT8(TELEM_DEVINFO_LAYOUT_AB_OTA, tracker.Info()->layout);
    tracker.OnPortOpened();  // maybe another dash
    TEST_ASSERT_FALSE(tracker.Info().has_value());
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_parse_reads_every_field);
    RUN_TEST(test_parse_a_pre_1_2_payload_reads_the_licence_as_unknown);
    RUN_TEST(test_parse_a_payload_between_layouts_reads_no_identity);
    RUN_TEST(test_old_fields_are_the_first_38_bytes);
    RUN_TEST(test_parse_ignores_what_a_newer_minor_appends);
    RUN_TEST(test_parse_rejects_a_short_payload);
    RUN_TEST(test_parse_version_without_terminator_stops_at_32_bytes);
    RUN_TEST(test_format);
    RUN_TEST(test_license_names);
    RUN_TEST(test_format_before_1_2_shows_the_licence_as_unknown);
    RUN_TEST(test_install_is_reported_only_after_the_self_test);
    RUN_TEST(test_pending_verify_is_no_verdict_even_with_the_rollback_flag);
    RUN_TEST(test_a_failed_self_test_is_reported_as_a_rollback);
    RUN_TEST(test_install_watch_gives_up_after_30_s);
    RUN_TEST(test_install_watch_asks_every_5_s_until_the_verdict);
    RUN_TEST(test_device_info_outside_an_update_is_no_report);
    RUN_TEST(test_nothing_before_the_port_opens);
    RUN_TEST(test_reply_is_announced_once);
    RUN_TEST(test_no_reply_within_2_s_is_unknown_once);
    RUN_TEST(test_timeout_is_about_2_s_of_session_ticks);
    RUN_TEST(test_late_reply_after_unknown_is_announced);
    RUN_TEST(test_changed_info_is_announced_again);
    RUN_TEST(test_reopen_waits_and_announces_again);
    RUN_TEST(test_info_is_the_last_device_info_since_the_port_opened);
    return UNITY_END();
}
