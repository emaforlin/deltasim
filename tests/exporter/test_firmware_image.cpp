/**
 * Host tests for the exporter's firmware image check (io/xfer/firmware_image.cpp, #125).
 *
 * Each image is built here byte by byte: an esp_image_header_t, a first segment
 * header, and an esp_app_desc_t at byte 32. A good one passes with its version;
 * each bad one fails exactly one check, with a message of its own.
 */

#include <unity.h>

#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "io/xfer/firmware_image.h"

void setUp(void) {}
void tearDown(void) {}

/* ── Helpers ─────────────────────────────────────────────────────────────── */

static void put_u16(std::vector<uint8_t>& image, size_t at, uint16_t v) {
    image[at] = static_cast<uint8_t>(v);
    image[at + 1] = static_cast<uint8_t>(v >> 8);
}

static void put_u32(std::vector<uint8_t>& image, size_t at, uint32_t v) {
    for (int i = 0; i < 4; i++) image[at + i] = static_cast<uint8_t>(v >> (8 * i));
}

/* An ESP32-S3 application image of `size` bytes, version `version`. */
static std::vector<uint8_t> make_image(size_t size, const char* version = "v1.2.3") {
    std::vector<uint8_t> image(size, 0x5A);
    std::memset(image.data(), 0, kEspAppDescOffset + kEspAppDescSize);
    image[0] = kEspImageMagic;
    image[1] = 4;  // segment count
    put_u16(image, kEspImageChipIdOffset, kEsp32S3ChipId);
    put_u32(image, kEspAppDescOffset, kEspAppDescMagic);
    std::memcpy(&image[kEspAppDescOffset + kEspAppDescVersionOffset], version, std::strlen(version));
    std::memcpy(&image[kEspAppDescOffset + kEspAppDescProjectOffset], "simracing_dash", 14);
    return image;
}

static FirmwareImageCheck check(const std::vector<uint8_t>& image) { return CheckFirmwareImage(image); }

/* ── A good image ────────────────────────────────────────────────────────── */

void test_an_esp32s3_application_passes_with_its_version(void) {
    const FirmwareImageCheck c = check(make_image(100000, "v1.4.0-3-gabc123"));
    TEST_ASSERT_TRUE_MESSAGE(c.ok(), c.message.c_str());
    TEST_ASSERT_EQUAL(FirmwareImageError::kNone, c.error);
    TEST_ASSERT_TRUE(c.message.empty());
    TEST_ASSERT_EQUAL_STRING("v1.4.0-3-gabc123", c.version.c_str());
    TEST_ASSERT_EQUAL_STRING("simracing_dash", c.project.c_str());
}

/* esp_app_desc_t.version is char[32] and not trusted to end in a NUL. */
void test_a_version_filling_its_field_is_read_to_32_bytes(void) {
    std::vector<uint8_t> image = make_image(4096);
    std::memset(&image[kEspAppDescOffset + kEspAppDescVersionOffset], 'x', 32);
    image[kEspAppDescOffset + kEspAppDescProjectOffset] = 'p';
    const FirmwareImageCheck c = check(image);
    TEST_ASSERT_TRUE(c.ok());
    TEST_ASSERT_EQUAL_size_t(32, c.version.size());
}

void test_exactly_the_slot_size_fits(void) {
    TEST_ASSERT_TRUE(check(make_image(kFirmwareSlotSize)).ok());
}

/* ── The partition layout (#157) ─────────────────────────────────────────── */

void test_the_layout_comes_from_the_image_descriptor(void) {
    std::vector<uint8_t> image = make_image(4096);
    put_u32(image, TELEM_IMAGE_DESC_OFFSET, TELEM_IMAGE_DESC_MAGIC);
    image[TELEM_IMAGE_DESC_OFFSET + 4] = TELEM_DEVINFO_LAYOUT_AB_OTA_KEYS;
    const FirmwareImageCheck c = check(image);
    TEST_ASSERT_TRUE(c.ok());
    TEST_ASSERT_EQUAL_UINT8(2, c.layout);
}

/* Firmware from before layout 2 has ordinary data there, or ends before it. */
void test_an_image_without_the_descriptor_is_layout_1(void) {
    TEST_ASSERT_EQUAL_UINT8(1, check(make_image(4096)).layout);

    std::vector<uint8_t> cut = make_image(4096);
    put_u32(cut, TELEM_IMAGE_DESC_OFFSET, TELEM_IMAGE_DESC_MAGIC);
    cut[TELEM_IMAGE_DESC_OFFSET + 4] = TELEM_DEVINFO_LAYOUT_AB_OTA_KEYS;
    cut.resize(TELEM_IMAGE_DESC_OFFSET + sizeof(telemetry_image_desc_t) - 1);
    const FirmwareImageCheck c = check(cut);
    TEST_ASSERT_TRUE(c.ok());
    TEST_ASSERT_EQUAL_UINT8(1, c.layout);
}

void test_only_the_dash_layout_is_accepted(void) {
    TEST_ASSERT_EQUAL_STRING("", CheckFirmwareLayout(1, 1).c_str());
    TEST_ASSERT_EQUAL_STRING("", CheckFirmwareLayout(2, 2).c_str());
    TEST_ASSERT_EQUAL_STRING(
        "the image is for partition layout 2 and the dash has layout 1: an update cannot change it, the dash needs a "
        "cable flash (idf.py flash)",
        CheckFirmwareLayout(2, 1).c_str());
    TEST_ASSERT_FALSE(CheckFirmwareLayout(1, 2).empty());
}

/* ── Each refusal ────────────────────────────────────────────────────────── */

void test_an_empty_file_is_refused(void) {
    const FirmwareImageCheck c = CheckFirmwareImage(nullptr, 0);
    TEST_ASSERT_EQUAL(FirmwareImageError::kEmpty, c.error);
    TEST_ASSERT_FALSE(c.ok());
}

void test_a_file_without_the_magic_is_refused(void) {
    std::vector<uint8_t> image = make_image(4096);
    image[0] = 0x7F;  // an ELF, say
    const FirmwareImageCheck c = check(image);
    TEST_ASSERT_EQUAL(FirmwareImageError::kNotEspImage, c.error);
    TEST_ASSERT_NOT_NULL(std::strstr(c.message.c_str(), "0x7F"));
    TEST_ASSERT_NOT_NULL(std::strstr(c.message.c_str(), "0xE9"));
}

void test_a_file_ending_inside_the_header_is_refused(void) {
    std::vector<uint8_t> image = make_image(4096);
    image.resize(kEspImageHeaderSize - 1);
    TEST_ASSERT_EQUAL(FirmwareImageError::kNotEspImage, check(image).error);
}

void test_another_chip_is_refused_by_name(void) {
    std::vector<uint8_t> image = make_image(4096);
    put_u16(image, kEspImageChipIdOffset, 0x0002);  // ESP_CHIP_ID_ESP32S2
    const FirmwareImageCheck c = check(image);
    TEST_ASSERT_EQUAL(FirmwareImageError::kWrongChip, c.error);
    TEST_ASSERT_NOT_NULL(std::strstr(c.message.c_str(), "ESP32-S2"));
    TEST_ASSERT_NOT_NULL(std::strstr(c.message.c_str(), "ESP32-S3"));
}

void test_a_file_over_4_mb_is_refused(void) {
    const FirmwareImageCheck c = check(make_image(kFirmwareSlotSize + 1));
    TEST_ASSERT_EQUAL(FirmwareImageError::kTooLarge, c.error);
    TEST_ASSERT_NOT_NULL(std::strstr(c.message.c_str(), std::to_string(kFirmwareSlotSize + 1).c_str()));
}

/* A bootloader also starts with 0xE9 and the chip id, but has no app descriptor. */
void test_a_file_without_esp_app_desc_is_refused(void) {
    std::vector<uint8_t> image = make_image(4096);
    put_u32(image, kEspAppDescOffset, 0xDEADBEEF);
    const FirmwareImageCheck c = check(image);
    TEST_ASSERT_EQUAL(FirmwareImageError::kNoAppDesc, c.error);
    TEST_ASSERT_NOT_NULL(std::strstr(c.message.c_str(), "0xABCD5432"));
}

void test_a_file_ending_before_esp_app_desc_is_refused(void) {
    std::vector<uint8_t> image = make_image(4096);
    image.resize(kEspAppDescOffset + kEspAppDescSize - 1);
    TEST_ASSERT_EQUAL(FirmwareImageError::kNoAppDesc, check(image).error);
}

/* The acceptance criterion: no magic, another chip, over 4 MB and no esp_app_desc_t
 * each say something different. */
void test_every_refusal_has_its_own_message(void) {
    std::vector<uint8_t> no_magic = make_image(4096);
    no_magic[0] = 0x00;
    std::vector<uint8_t> other_chip = make_image(4096);
    put_u16(other_chip, kEspImageChipIdOffset, 0x0000);
    std::vector<uint8_t> no_desc = make_image(4096);
    put_u32(no_desc, kEspAppDescOffset, 0);

    const std::vector<FirmwareImageCheck> checks = {
        CheckFirmwareImage(nullptr, 0), check(no_magic), check(other_chip), check(make_image(kFirmwareSlotSize + 4096)),
        check(no_desc),
    };
    std::set<std::string> messages;
    std::set<FirmwareImageError> errors;
    for (const FirmwareImageCheck& c : checks) {
        TEST_ASSERT_FALSE(c.ok());
        TEST_ASSERT_FALSE(c.message.empty());
        TEST_ASSERT_TRUE(c.version.empty());
        messages.insert(c.message);
        errors.insert(c.error);
    }
    TEST_ASSERT_EQUAL_size_t(checks.size(), messages.size());
    TEST_ASSERT_EQUAL_size_t(checks.size(), errors.size());
}

/* ── Reading the file ────────────────────────────────────────────────────── */

void test_read_firmware_file_reads_every_byte(void) {
    const std::string path = "test_firmware_image with spaces.bin";
    const std::vector<uint8_t> image = make_image(70000);
    FILE* f = std::fopen(path.c_str(), "wb");
    TEST_ASSERT_NOT_NULL(f);
    TEST_ASSERT_EQUAL_size_t(image.size(), std::fwrite(image.data(), 1, image.size(), f));
    std::fclose(f);

    std::vector<uint8_t> read;
    std::string error;
    TEST_ASSERT_TRUE_MESSAGE(ReadFirmwareFile(path, &read, &error), error.c_str());
    TEST_ASSERT_TRUE(read == image);
    std::remove(path.c_str());
}

void test_read_firmware_file_reports_a_missing_file(void) {
    std::vector<uint8_t> read;
    std::string error;
    TEST_ASSERT_FALSE(ReadFirmwareFile("no/such/fw.bin", &read, &error));
    TEST_ASSERT_NOT_NULL(std::strstr(error.c_str(), "no/such/fw.bin"));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_an_esp32s3_application_passes_with_its_version);
    RUN_TEST(test_a_version_filling_its_field_is_read_to_32_bytes);
    RUN_TEST(test_exactly_the_slot_size_fits);
    RUN_TEST(test_the_layout_comes_from_the_image_descriptor);
    RUN_TEST(test_an_image_without_the_descriptor_is_layout_1);
    RUN_TEST(test_only_the_dash_layout_is_accepted);
    RUN_TEST(test_an_empty_file_is_refused);
    RUN_TEST(test_a_file_without_the_magic_is_refused);
    RUN_TEST(test_a_file_ending_inside_the_header_is_refused);
    RUN_TEST(test_another_chip_is_refused_by_name);
    RUN_TEST(test_a_file_over_4_mb_is_refused);
    RUN_TEST(test_a_file_without_esp_app_desc_is_refused);
    RUN_TEST(test_a_file_ending_before_esp_app_desc_is_refused);
    RUN_TEST(test_every_refusal_has_its_own_message);
    RUN_TEST(test_read_firmware_file_reads_every_byte);
    RUN_TEST(test_read_firmware_file_reports_a_missing_file);
    return UNITY_END();
}
