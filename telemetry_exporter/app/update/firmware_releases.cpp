#include "firmware_releases.h"

#include <memory>
#include <utility>

#include "cJSON.h"
#include "semver.h"

namespace {

constexpr std::string_view kTagPrefix = "fw-v";
constexpr std::string_view kGitHub = "https://github.com/";
constexpr std::string_view kReleases = "/releases/";

struct JsonDeleter {
    void operator()(cJSON* json) const { cJSON_Delete(json); }
};
using JsonPtr = std::unique_ptr<cJSON, JsonDeleter>;

}  // namespace

std::string ReleaseListUrl(const std::string& base, int page) {
    const std::string query = "?per_page=" + std::to_string(kReleasesPerPage) + "&page=" + std::to_string(page);
    if (base.size() > kGitHub.size() + kReleases.size() && base.starts_with(kGitHub) && base.ends_with(kReleases)) {
        const std::string repo = base.substr(kGitHub.size(), base.size() - kGitHub.size() - kReleases.size());
        return "https://api.github.com/repos/" + repo + "/releases" + query;
    }
    return base + "releases.json" + query;
}

ReleaseListParse ParseReleaseList(std::string_view json) {
    /* A terminated copy, so that anything after the JSON is refused too. */
    const std::string text(json);
    const JsonPtr root(cJSON_ParseWithLengthOpts(text.c_str(), text.size() + 1, nullptr, 1));
    ReleaseListParse parse;
    if (!root) {
        parse.error = "not JSON";
        return parse;
    }
    if (!cJSON_IsArray(root.get())) {
        parse.error = "not a list of releases";
        return parse;
    }
    std::vector<Release> releases;
    const cJSON* item = nullptr;
    cJSON_ArrayForEach(item, root.get()) {
        /* An entry that is not an object has no members, and a missing flag is not false. */
        const cJSON* tag = cJSON_GetObjectItemCaseSensitive(item, "tag_name");
        Release release;
        if (cJSON_IsString(tag)) release.tag = tag->valuestring;
        release.published = cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(item, "draft")) &&
                            cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(item, "prerelease"));
        releases.push_back(std::move(release));
    }
    parse.releases = std::move(releases);
    return parse;
}

std::optional<std::string> NewestFirmwareVersion(const std::vector<Release>& releases) {
    std::optional<std::string> newest;
    SemVer highest;
    for (const Release& release : releases) {
        if (!release.published || !release.tag.starts_with(kTagPrefix)) continue;
        std::string text = release.tag.substr(kTagPrefix.size());
        const std::optional<SemVer> version = ParseSemVer(text);
        /* ParseSemVer() drops build metadata; a release has none. */
        if (!version || !IsRelease(*version) || text.find('+') != std::string::npos) continue;
        if (newest && CompareSemVer(*version, highest) <= 0) continue;
        highest = *version;
        newest = std::move(text);
    }
    return newest;
}
