#include "firmware_image.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <utility>

namespace {

/* Anything this big is not a firmware image, and is not worth reading into memory
 * to say so. Below it, CheckFirmwareImage() gives the precise answer. */
constexpr uintmax_t kMaxFirmwareFileSize = 16u * kFirmwareSlotSize;

uint16_t ReadU16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

uint32_t ReadU32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

/* A NUL-padded char[] field, not trusted to be terminated. */
std::string ReadText(const uint8_t* p, size_t max) {
    const char* text = reinterpret_cast<const char*>(p);
    return std::string(text, strnlen(text, max));
}

std::string Hex(uint32_t value, int digits) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%0*X", digits, static_cast<unsigned>(value));
    return buf;
}

/* esp_chip_id_t names, for the message only. */
std::string ChipName(uint16_t id) {
    switch (id) {
        case 0x0000:
            return "ESP32";
        case 0x0002:
            return "ESP32-S2";
        case 0x0005:
            return "ESP32-C3";
        case 0x0009:
            return "ESP32-S3";
        case 0x000C:
            return "ESP32-C2";
        case 0x000D:
            return "ESP32-C6";
        case 0x0010:
            return "ESP32-H2";
        case 0x0012:
            return "ESP32-P4";
        default:
            return "an unknown chip";
    }
}

FirmwareImageCheck Refuse(FirmwareImageError error, std::string message) {
    FirmwareImageCheck check;
    check.error = error;
    check.message = std::move(message);
    return check;
}

}  // namespace

FirmwareImageCheck CheckFirmwareImage(const uint8_t* data, size_t len) {
    if (data == nullptr || len == 0) {
        return Refuse(FirmwareImageError::kEmpty, "the file is empty");
    }
    if (data[0] != kEspImageMagic) {
        return Refuse(FirmwareImageError::kNotEspImage, "not an ESP firmware image: byte 0 is " + Hex(data[0], 2) +
                                                            ", not " + Hex(kEspImageMagic, 2));
    }
    if (len < kEspImageHeaderSize) {
        return Refuse(FirmwareImageError::kNotEspImage,
                      "not an ESP firmware image: " + std::to_string(len) + " bytes, shorter than the " +
                          std::to_string(kEspImageHeaderSize) + "-byte image header");
    }

    const uint16_t chip = ReadU16(data + kEspImageChipIdOffset);
    if (chip != kEsp32S3ChipId) {
        return Refuse(FirmwareImageError::kWrongChip,
                      "built for " + ChipName(chip) + " (chip id " + std::to_string(chip) +
                          "), not the dash's ESP32-S3 (chip id " + std::to_string(kEsp32S3ChipId) + ")");
    }

    if (len < kEspAppDescOffset + kEspAppDescSize) {
        return Refuse(FirmwareImageError::kNoAppDesc, "not an application image: the file ends at byte " +
                                                          std::to_string(len) + ", before the esp_app_desc_t at byte " +
                                                          std::to_string(kEspAppDescOffset));
    }
    const uint8_t* desc = data + kEspAppDescOffset;
    const uint32_t magic = ReadU32(desc);
    if (magic != kEspAppDescMagic) {
        return Refuse(FirmwareImageError::kNoAppDesc, "not an application image: no esp_app_desc_t at byte " +
                                                          std::to_string(kEspAppDescOffset) + " (found " +
                                                          Hex(magic, 8) + ", not " + Hex(kEspAppDescMagic, 8) + ")");
    }

    if (len > kFirmwareSlotSize) {
        return Refuse(FirmwareImageError::kTooLarge, std::to_string(len) +
                                                         " bytes do not fit the dash's 4 MB firmware slot (" +
                                                         std::to_string(kFirmwareSlotSize) + " bytes)");
    }

    FirmwareImageCheck check;
    check.version = ReadText(desc + kEspAppDescVersionOffset, 32);
    check.project = ReadText(desc + kEspAppDescProjectOffset, 32);
    if (len >= TELEM_IMAGE_DESC_OFFSET + sizeof(telemetry_image_desc_t)) {
        telemetry_image_desc_t image_desc;
        std::memcpy(&image_desc, data + TELEM_IMAGE_DESC_OFFSET, sizeof(image_desc));
        if (image_desc.magic == TELEM_IMAGE_DESC_MAGIC) {
            check.layout = image_desc.layout;
        }
    }
    return check;
}

std::string CheckFirmwareLayout(uint8_t image_layout, uint8_t dash_layout) {
    if (image_layout == dash_layout) {
        return "";
    }
    return "the image is for partition layout " + std::to_string(image_layout) + " and the dash has layout " +
           std::to_string(dash_layout) + ": an update cannot change it, the dash needs a cable flash (idf.py flash)";
}

bool ReadFirmwareFile(const std::string& path, std::vector<uint8_t>* bytes, std::string* error) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        *error = "cannot open " + path;
        return false;
    }
    const std::streamoff size = file.tellg();
    if (size < 0) {
        *error = "cannot read " + path;
        return false;
    }
    if (static_cast<uintmax_t>(size) > kMaxFirmwareFileSize) {
        *error = path + " is " + std::to_string(size / (1024 * 1024)) + " MB, far too large for a firmware image";
        return false;
    }
    bytes->assign(static_cast<size_t>(size), 0);
    file.seekg(0);
    if (size > 0 && !file.read(reinterpret_cast<char*>(bytes->data()), size)) {
        *error = "cannot read " + path;
        return false;
    }
    return true;
}
