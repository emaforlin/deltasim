/**
 * @file firmware_releases.h
 * @brief GitHub's release list, and which of its releases is the newest firmware (#227).
 *
 * The repository releases more than firmware, so "latest" may be another product's:
 * the firmware is the highest fw-v<version> that is neither a draft nor a pre-release.
 * The list comes in pages, from GitHub's REST API for a GitHub base and from
 * <base>releases.json for a test server (--update-url).
 *
 * Platform-free; tested in tests/exporter/test_firmware_releases.cpp.
 */

#ifndef FIRMWARE_RELEASES_H
#define FIRMWARE_RELEASES_H

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

inline constexpr int kReleasesPerPage = 100;  // GitHub's maximum
inline constexpr int kReleaseListMaxPages = 10;
inline constexpr size_t kReleaseListMaxBytes = 16 * 1024 * 1024;  // of one page

struct Release {
    std::string tag;         // empty when the entry has none
    bool published = false;  // neither a draft nor a pre-release
};

struct ReleaseListParse {
    std::optional<std::vector<Release>> releases;  // every entry of the page, usable or not
    std::string error;                             // why there is no list, one line
};

/** @brief Where page `page` (from 1) of the release list is, for `base` (normalized). */
std::string ReleaseListUrl(const std::string& base, int page);

/** @brief Read one page of GitHub's release list: an array of {tag_name, draft, prerelease, ...}. */
ReleaseListParse ParseReleaseList(std::string_view json);

/** @brief The highest version published as fw-v<major>.<minor>.<patch>, without the prefix. */
std::optional<std::string> NewestFirmwareVersion(const std::vector<Release>& releases);

#endif /* FIRMWARE_RELEASES_H */
