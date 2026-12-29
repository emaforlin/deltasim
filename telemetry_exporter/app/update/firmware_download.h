/**
 * @file firmware_download.h
 * @brief Is a downloaded file the firmware the manifest names? (#128)
 *
 * Platform-free; tested in tests/exporter/test_firmware_download.cpp.
 */

#ifndef FIRMWARE_DOWNLOAD_H
#define FIRMWARE_DOWNLOAD_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "firmware_policy.h"

/** @brief The SHA-256 of @p data as 64 lower-case hex digits. */
std::string Sha256Hex(const uint8_t* data, size_t len);

/**
 * @brief Size, then sha256, then CheckFirmwareImage() and the image's own version,
 *        then its signature with the key in @p public_key_pem (#224).
 * @return "" when the bytes are the manifest's firmware, else why not, one line.
 */
std::string CheckDownloadedFirmware(const std::vector<uint8_t>& bytes, const FirmwareManifest& m,
                                    std::string_view public_key_pem);

#endif /* FIRMWARE_DOWNLOAD_H */
