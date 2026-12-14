/**
 * @file semver.h
 * @brief SemVer 2.0 versions, for comparing the dash's firmware with the published one (#128).
 *
 * MAJOR.MINOR.PATCH, with an optional -pre.release part and an optional +build part,
 * which is ignored. A development build ("0.0.0-<hash>", fw/CMakeLists.txt) therefore
 * sorts below every release. Platform-free; tested in tests/exporter/test_firmware_policy.cpp.
 */

#ifndef SEMVER_H
#define SEMVER_H

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct SemVer {
    std::array<uint64_t, 3> core{};       // MAJOR, MINOR, PATCH
    std::vector<std::string> prerelease;  // dot-separated identifiers; empty for a release
};

/**
 * @brief Read a version. Each number is 1 to 9 digits with no leading zero unless it is 0;
 *        pre-release identifiers are non-empty [0-9A-Za-z-]. Build metadata is dropped.
 */
std::optional<SemVer> ParseSemVer(std::string_view text);

/** @brief <0, 0 or >0, in the order of SemVer 2.0 §11. */
int CompareSemVer(const SemVer& a, const SemVer& b);

inline bool IsRelease(const SemVer& v) { return v.prerelease.empty(); }

#endif /* SEMVER_H */
