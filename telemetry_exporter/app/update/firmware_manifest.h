/**
 * @file firmware_manifest.h
 * @brief firmware/stable.json, as tools/release_fw.py writes it, and where it is (#128).
 *
 * Platform-free; tested in tests/exporter/test_firmware_manifest.cpp.
 */

#ifndef FIRMWARE_MANIFEST_H
#define FIRMWARE_MANIFEST_H

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "firmware_policy.h"

inline constexpr const char* kDefaultUpdateBaseUrl = "https://delta.e22labs.com/api/updates/";
inline constexpr size_t kManifestMaxBytes = 64 * 1024;

struct ManifestParse {
    std::optional<FirmwareManifest> manifest;
    std::string error;  // why there is no manifest, one line
};

/** @brief Read the manifest; every field must be present and usable. Unknown ones are ignored. */
ManifestParse ParseFirmwareManifest(std::string_view json);

/** @brief `base` with its trailing '/'. */
std::string NormalizeBaseUrl(std::string base);

/** @brief Where the manifest is under `base` (normalized). */
std::string ManifestUrl(const std::string& base);

/** @brief Where the manifest's image is under `base` (normalized). */
std::string FirmwareUrl(const std::string& base, const FirmwareManifest& m);

#endif /* FIRMWARE_MANIFEST_H */
