/**
 * @file firmware_image.h
 * @brief What the exporter checks in a firmware file before it writes a byte to the dash (#125).
 *
 * The dash checks the image itself once the whole transfer is in: esp_ota_end()
 * validates the header and the signature. These checks only catch the wrong file
 * early, each with its own message, before ENTER_UPDATE parks the dash's display:
 *
 *   - byte 0 is the ESP image magic, 0xE9;
 *   - the header names the ESP32-S3 (chip id 9);
 *   - the first segment starts with esp_app_desc_t (magic 0xABCD5432 at byte 32),
 *     so it is an application and not a bootloader or a partition table; its
 *     version is what BEGIN and the log name;
 *   - it fits a 4 MB OTA slot (fw/partitions.csv).
 *
 * CheckFirmwareLayout() then compares the partition layout the image was built for
 * (telemetry_image_desc_t, right after esp_app_desc_t) with the dash's (#157).
 *
 * Layouts from ESP-IDF's esp_image_format.h (esp_image_header_t, 24 bytes, and the
 * 8-byte segment header after it) and esp_app_desc.h (esp_app_desc_t, 256 bytes).
 * Platform-free; tested in tests/exporter/test_firmware_image.cpp.
 */

#ifndef FIRMWARE_IMAGE_H
#define FIRMWARE_IMAGE_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "telemetry_protocol.h"

/* An OTA slot: ota_0 and ota_1 in fw/partitions.csv. The dash checks BEGIN's size
 * against the slot it will write, so this is only the early answer. */
constexpr uint32_t kFirmwareSlotSize = 4u * 1024u * 1024u;

constexpr uint8_t kEspImageMagic = 0xE9;           // esp_image_header_t.magic
constexpr size_t kEspImageHeaderSize = 24;         // esp_image_header_t
constexpr size_t kEspImageChipIdOffset = 12;       // esp_image_header_t.chip_id, u16
constexpr uint16_t kEsp32S3ChipId = 0x0009;        // ESP_CHIP_ID_ESP32S3
constexpr uint32_t kEspAppDescMagic = 0xABCD5432;  // ESP_APP_DESC_MAGIC_WORD
constexpr size_t kEspAppDescOffset = 32;           // the header, then the first segment's 8-byte header
constexpr size_t kEspAppDescSize = 256;            // esp_app_desc_t
constexpr size_t kEspAppDescVersionOffset = 16;    // esp_app_desc_t.version, char[32]
constexpr size_t kEspAppDescProjectOffset = 48;    // esp_app_desc_t.project_name, char[32]

enum class FirmwareImageError {
    kNone,
    kEmpty,        // a file of 0 bytes
    kNotEspImage,  // byte 0 is not 0xE9, or the file ends inside the image header
    kWrongChip,    // built for another chip than the ESP32-S3
    kNoAppDesc,    // no esp_app_desc_t at byte 32: not an application image
    kTooLarge,     // over kFirmwareSlotSize
};

struct FirmwareImageCheck {
    FirmwareImageError error = FirmwareImageError::kNone;
    std::string message;  // why it was refused, one line; empty when it passed
    std::string version;  // esp_app_desc_t.version when it passed
    std::string project;  // esp_app_desc_t.project_name when it passed
    /* The partition layout it boots on, when it passed. An image without a
     * telemetry_image_desc_t is from before layout 2. */
    uint8_t layout = TELEM_DEVINFO_LAYOUT_AB_OTA;

    bool ok() const { return error == FirmwareImageError::kNone; }
};

/** @brief Run the checks above, in that order, and stop at the first that fails. */
FirmwareImageCheck CheckFirmwareImage(const uint8_t* data, size_t len);

inline FirmwareImageCheck CheckFirmwareImage(const std::vector<uint8_t>& image) {
    return CheckFirmwareImage(image.data(), image.size());
}

/**
 * @brief Can an image for @p image_layout be installed on a dash with @p dash_layout?
 *
 * Only when they are the same: the image looks for the partition table where its own
 * layout has it, so on another one it aborts at boot and rolls back, and an update
 * never writes the table. Both are TELEM_DEVINFO_LAYOUT_*, the dash's from DEVICE_INFO.
 *
 * @return "" when it can, else why not, one line.
 */
std::string CheckFirmwareLayout(uint8_t image_layout, uint8_t dash_layout);

/**
 * @brief Read a whole firmware file.
 * @return false, with @p error saying why, when it cannot be opened or read, or is
 *         far beyond any firmware image (CheckFirmwareImage() judges the rest).
 */
bool ReadFirmwareFile(const std::string& path, std::vector<uint8_t>* bytes, std::string* error);

#endif /* FIRMWARE_IMAGE_H */
