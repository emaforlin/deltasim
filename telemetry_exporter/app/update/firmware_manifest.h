/**
 * @file firmware_manifest.h
 * @brief stable.json, as tools/release_fw.py writes it, and where it is (#128, #213).
 *
 * A firmware release is a GitHub Release of simracing_dash, tagged fw-v<version>, with
 * fw.bin and stable.json attached. Under a base, the manifest is
 * <base>latest/download/stable.json and the image <base>download/<path>, with
 * path = "fw-v<version>/fw.bin". A test server (--update-url) serves the same two paths.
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

inline constexpr const char* kDefaultUpdateBaseUrl = "https://github.com/emaforlin/simracing_dash/releases/";
inline constexpr size_t kManifestMaxBytes = 64 * 1024;

struct ManifestParse {
    std::optional<FirmwareManifest> manifest;
    std::string error;  // why there is no manifest, one line
};

/** @brief Read the manifest; every field must be present and usable. Unknown ones are ignored. */
ManifestParse ParseFirmwareManifest(std::string_view json);

/** @brief `base` with its trailing '/'. */
std::string NormalizeBaseUrl(std::string base);

/** @brief Where the latest release's manifest is under `base` (normalized): `latest/download/stable.json`. */
std::string ManifestUrl(const std::string& base);

/** @brief Where the manifest's image is under `base` (normalized): `download/` + its path. */
std::string FirmwareUrl(const std::string& base, const FirmwareManifest& m);

#endif /* FIRMWARE_MANIFEST_H */
