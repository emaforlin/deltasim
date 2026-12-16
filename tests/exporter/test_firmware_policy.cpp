// The exporter's firmware offer (#128): SemVer order, and what DecideFirmwareAction()
// does with the dash's DEVICE_INFO and the published manifest, one case per rule.

#include <unity.h>

#include <optional>
#include <string>

#include "firmware_policy.h"
#include "semver.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

constexpr ProtocolVersion kExporter{1, 2};

std::optional<DashDeviceInfo> Dash(const char* version, uint8_t major = 1, uint8_t minor = 2, uint8_t layout = 2) {
    DashDeviceInfo dash;
    dash.fw_version = version;
    dash.proto_major = major;
    dash.proto_minor = minor;
    dash.layout = layout;
    return dash;
}

std::optional<FirmwareManifest> Manifest(const char* version, uint8_t major = 1, uint8_t layout = 2) {
    FirmwareManifest manifest;
    manifest.version = version;
    manifest.proto_major = major;
    manifest.proto_minor = 2;
    manifest.layout = layout;
    return manifest;
}

void Expect(FirmwareAction action, const char* reason, const FirmwareDecision& decision) {
    TEST_ASSERT_EQUAL_INT(static_cast<int>(action), static_cast<int>(decision.action));
    TEST_ASSERT_EQUAL_STRING(reason, decision.reason.c_str());
}

int Order(const char* a, const char* b) {
    const auto va = ParseSemVer(a);
    const auto vb = ParseSemVer(b);
    TEST_ASSERT_TRUE_MESSAGE(va.has_value(), a);
    TEST_ASSERT_TRUE_MESSAGE(vb.has_value(), b);
    return CompareSemVer(*va, *vb);
}

void Below(const char* a, const char* b) {
    TEST_ASSERT_LESS_THAN_INT_MESSAGE(0, Order(a, b), a);
    TEST_ASSERT_GREATER_THAN_INT_MESSAGE(0, Order(b, a), b);
}

}  // namespace

/* ── Versions ────────────────────────────────────────────────────────────── */

void test_the_three_numbers_compare_as_numbers(void) {
    Below("1.9.0", "1.10.0");
    Below("1.0.9", "1.0.10");
    Below("9.0.0", "10.0.0");
    TEST_ASSERT_EQUAL_INT(0, Order("1.4.0", "1.4.0"));
}

void test_a_pre_release_is_below_its_release(void) {
    Below("0.0.0-1a2b3c4", "0.0.1");
    Below("0.0.0-1a2b3c4", "0.0.0");
    Below("1.4.0-3-gabc123", "1.4.0");
    Below("1.3.0", "1.4.0-3-gabc123");
}

/* The example chain of SemVer 2.0 §11.4. */
void test_pre_release_identifiers_order(void) {
    const char* chain[] = {"1.0.0-alpha",  "1.0.0-alpha.1", "1.0.0-alpha.beta", "1.0.0-beta",
                           "1.0.0-beta.2", "1.0.0-beta.11", "1.0.0-rc.1",       "1.0.0"};
    for (size_t i = 0; i + 1 < std::size(chain); i++) Below(chain[i], chain[i + 1]);
}

void test_build_metadata_is_ignored(void) {
    TEST_ASSERT_EQUAL_INT(0, Order("1.2.3+abc", "1.2.3"));
    TEST_ASSERT_EQUAL_INT(0, Order("1.2.3-rc.1+abc", "1.2.3-rc.1+def"));
}

void test_strings_that_are_not_versions(void) {
    const char* rejected[] = {"v1.2.3",  "1.2",     "01.2.3",    "1.2.3-",     "",          "1.2.3.4",
                              "1.2.x",   "1..3",    "1.2.3-a..b", "1.2.3-a_b", "1234567890.0.0"};
    for (const char* text : rejected) TEST_ASSERT_FALSE_MESSAGE(ParseSemVer(text).has_value(), text);
}

/* ── Policy ──────────────────────────────────────────────────────────────── */

void test_no_manifest_is_nothing(void) {
    const FirmwareDecision d = DecideFirmwareAction(Dash("1.3.0"), kExporter, std::nullopt);
    Expect(FirmwareAction::kNone, "", d);
    TEST_ASSERT_TRUE(d.version.empty());
}

void test_a_newer_version_is_offered(void) {
    const FirmwareDecision d = DecideFirmwareAction(Dash("1.3.0"), kExporter, Manifest("1.4.0"));
    Expect(FirmwareAction::kOfferUpdate, "Firmware 1.4.0 is available; the dash runs 1.3.0.", d);
    TEST_ASSERT_EQUAL_STRING("1.4.0", d.version.c_str());
}

void test_a_newer_minor_is_still_offered(void) {
    auto manifest = Manifest("1.4.0");
    manifest->proto_minor = 3;
    TEST_ASSERT_EQUAL_INT(static_cast<int>(FirmwareAction::kOfferUpdate),
                          static_cast<int>(DecideFirmwareAction(Dash("1.3.0"), kExporter, manifest).action));
}

void test_the_same_or_an_older_version_is_up_to_date(void) {
    Expect(FirmwareAction::kNone, "Firmware 1.4.0 is up to date.",
           DecideFirmwareAction(Dash("1.4.0"), kExporter, Manifest("1.4.0")));
    Expect(FirmwareAction::kNone, "Firmware 1.10.0 is up to date.",
           DecideFirmwareAction(Dash("1.10.0"), kExporter, Manifest("1.9.0")));
}

void test_a_dash_without_device_info_is_unknown(void) {
    Expect(FirmwareAction::kUnknownDash,
           "Firmware 1.4.0 is available, but this dash does not say which firmware it runs: update it by cable.",
           DecideFirmwareAction(std::nullopt, kExporter, Manifest("1.4.0")));
}

void test_a_dash_version_that_is_not_semver_says_nothing(void) {
    Expect(FirmwareAction::kNone, "", DecideFirmwareAction(Dash("abc123"), kExporter, Manifest("1.4.0")));
}

void test_a_higher_protocol_major_needs_a_newer_exporter(void) {
    Expect(FirmwareAction::kNeedsNewerExporter,
           "Firmware 2.0.0 needs a newer exporter: it speaks protocol 2, this exporter 1.2.",
           DecideFirmwareAction(Dash("1.3.0"), kExporter, Manifest("2.0.0", 2)));
}

void test_a_lower_protocol_major_says_nothing(void) {
    Expect(FirmwareAction::kNone, "", DecideFirmwareAction(Dash("1.3.0"), kExporter, Manifest("1.4.0", 0)));
}

void test_a_protocol_1_0_dash_is_updated_by_cable(void) {
    Expect(FirmwareAction::kCableUpdateNeeded,
           "Firmware 1.4.0 is available, but this dash runs protocol 1.0, which cannot be updated from the "
           "exporter: update it by cable.",
           DecideFirmwareAction(Dash("1.3.0", 1, 0), kExporter, Manifest("1.4.0")));
}

void test_a_dash_of_another_major_is_updated_by_cable(void) {
    TEST_ASSERT_EQUAL_INT(static_cast<int>(FirmwareAction::kCableUpdateNeeded),
                          static_cast<int>(DecideFirmwareAction(Dash("1.3.0", 2, 0), kExporter,
                                                                Manifest("1.4.0"))
                                               .action));
}

void test_another_layout_is_updated_by_cable(void) {
    Expect(FirmwareAction::kCableUpdateNeeded,
           "Firmware 1.4.0 is available, but it is built for partition layout 2 and this dash has layout 1: "
           "update it by cable.",
           DecideFirmwareAction(Dash("1.3.0", 1, 2, 1), kExporter, Manifest("1.4.0")));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_the_three_numbers_compare_as_numbers);
    RUN_TEST(test_a_pre_release_is_below_its_release);
    RUN_TEST(test_pre_release_identifiers_order);
    RUN_TEST(test_build_metadata_is_ignored);
    RUN_TEST(test_strings_that_are_not_versions);
    RUN_TEST(test_no_manifest_is_nothing);
    RUN_TEST(test_a_newer_version_is_offered);
    RUN_TEST(test_a_newer_minor_is_still_offered);
    RUN_TEST(test_the_same_or_an_older_version_is_up_to_date);
    RUN_TEST(test_a_dash_without_device_info_is_unknown);
    RUN_TEST(test_a_dash_version_that_is_not_semver_says_nothing);
    RUN_TEST(test_a_higher_protocol_major_needs_a_newer_exporter);
    RUN_TEST(test_a_lower_protocol_major_says_nothing);
    RUN_TEST(test_a_protocol_1_0_dash_is_updated_by_cable);
    RUN_TEST(test_a_dash_of_another_major_is_updated_by_cable);
    RUN_TEST(test_another_layout_is_updated_by_cable);
    return UNITY_END();
}
