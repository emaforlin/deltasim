/**
 * @file firmware_manifest.h
 * @brief stable.json, as tools/release_fw.py writes it, and where it is (#128, #213).
 *
 * A firmware release is a GitHub Release of deltasim, tagged fw-v<version>, with
 * fw.bin and stable.json attached. The exporter finds the newest one in the release
 * list (firmware_releases.h), which for a GitHub base is in GitHub's REST API. Under
 * a base, its manifest is <base>download/fw-v<version>/stable.json and its image
 * <base>download/<path>, with path = "fw-v<version>/fw.bin". A test server
 * (--update-url) serves three paths: releases.json, download/fw-v<version>/stable.json
 * and download/fw-v<version>/fw.bin. The smallest releases.json is
 * [{"tag_name": "fw-v1.4.0", "draft": false, "prerelease": false}].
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

inline constexpr const char* kDefaultUpdateBaseUrl = "https://github.com/emaforlin/deltasim/releases/";
inline constexpr size_t kManifestMaxBytes = 64 * 1024;

struct ManifestParse {
    std::optional<FirmwareManifest> manifest;
    std::string error;  // why there is no manifest, one line
};

/** @brief Read the manifest; every field must be present and usable. Unknown ones are ignored. */
ManifestParse ParseFirmwareManifest(std::string_view json);

/** @brief `base` with its trailing '/'. */
std::string NormalizeBaseUrl(std::string base);

/** @brief Where `version`'s manifest is under `base` (normalized): `download/fw-v<version>/stable.json`. */
std::string ManifestUrl(const std::string& base, const std::string& version);

/** @brief Where the manifest's image is under `base` (normalized): `download/` + its path. */
std::string FirmwareUrl(const std::string& base, const FirmwareManifest& m);

#endif /* FIRMWARE_MANIFEST_H */
