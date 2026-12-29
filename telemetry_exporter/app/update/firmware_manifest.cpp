#include "firmware_manifest.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>

#include "cJSON.h"
#include "io/xfer/firmware_image.h"
#include "semver.h"

namespace {

struct JsonDeleter {
    void operator()(cJSON* json) const { cJSON_Delete(json); }
};
using JsonPtr = std::unique_ptr<cJSON, JsonDeleter>;

/* A value from the manifest, fit for one log line. */
std::string Printable(std::string text) {
    std::replace_if(text.begin(), text.end(), [](unsigned char c) { return std::iscntrl(c) != 0; }, '?');
    return text;
}

std::string Missing(const char* field) { return std::string("\"") + field + "\" is missing"; }

std::string IsNot(const char* field, const std::string& what) {
    return std::string("\"") + field + "\" is not " + what;
}

/* Each reader returns false and sets *error when the member is absent or unusable. */

bool ReadString(const cJSON* object, const char* key, const char* field, const std::string& what, std::string* out,
                std::string* error) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(object, key);
    if (!item) {
        *error = Missing(field);
        return false;
    }
    if (!cJSON_IsString(item)) {
        *error = IsNot(field, what);
        return false;
    }
    *out = item->valuestring;
    return true;
}

bool ReadInteger(const cJSON* object, const char* key, const char* field, uint32_t min, uint32_t max, uint32_t* out,
                 std::string* error) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(object, key);
    if (!item) {
        *error = Missing(field);
        return false;
    }
    const double value = cJSON_IsNumber(item) ? item->valuedouble : -1.0;
    if (!cJSON_IsNumber(item) || value != std::floor(value) || value < min || value > max) {
        *error = IsNot(field, "an integer from " + std::to_string(min) + " to " + std::to_string(max));
        return false;
    }
    *out = static_cast<uint32_t>(value);
    return true;
}

bool ReadManifest(const cJSON* root, FirmwareManifest* m, std::string* error) {
    std::string product;
    if (!ReadString(root, "product", "product", "a string", &product, error)) return false;
    if (product != "firmware") {
        *error = "\"product\" is \"" + Printable(product) + "\", not \"firmware\"";
        return false;
    }

    if (!ReadString(root, "version", "version", "a release X.Y.Z", &m->version, error)) return false;
    const std::optional<SemVer> version = ParseSemVer(m->version);
    /* ParseSemVer() drops build metadata; a release has none. */
    if (!version || !IsRelease(*version) || m->version.find('+') != std::string::npos) {
        *error = IsNot("version", "a release X.Y.Z");
        return false;
    }

    const cJSON* protocol = cJSON_GetObjectItemCaseSensitive(root, "protocol");
    if (!protocol) {
        *error = Missing("protocol");
        return false;
    }
    if (!cJSON_IsObject(protocol)) {
        *error = IsNot("protocol", "an object");
        return false;
    }
    uint32_t proto_major = 0;
    uint32_t proto_minor = 0;
    uint32_t layout = 0;
    if (!ReadInteger(protocol, "major", "protocol.major", 0, 255, &proto_major, error) ||
        !ReadInteger(protocol, "minor", "protocol.minor", 0, 255, &proto_minor, error) ||
        !ReadInteger(root, "layout", "layout", 0, 255, &layout, error)) {
        return false;
    }
    m->proto_major = static_cast<uint8_t>(proto_major);
    m->proto_minor = static_cast<uint8_t>(proto_minor);
    m->layout = static_cast<uint8_t>(layout);

    if (!ReadString(root, "path", "path", "a string", &m->path, error)) return false;
    const std::string expected_path = "fw-v" + m->version + "/fw.bin";
    if (m->path != expected_path) {
        *error = "\"path\" is \"" + Printable(m->path) + "\", not \"" + expected_path + "\"";
        return false;
    }

    if (!ReadString(root, "sha256", "sha256", "64 hex digits", &m->sha256, error)) return false;
    if (m->sha256.size() != 64 ||
        !std::all_of(m->sha256.begin(), m->sha256.end(), [](unsigned char c) { return std::isxdigit(c) != 0; })) {
        *error = IsNot("sha256", "64 hex digits");
        return false;
    }
    std::transform(m->sha256.begin(), m->sha256.end(), m->sha256.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    return ReadInteger(root, "size", "size", 1, kFirmwareSlotSize, &m->size, error);
}

}  // namespace

ManifestParse ParseFirmwareManifest(std::string_view json) {
    /* A terminated copy, so that anything after the JSON is refused too. */
    const std::string text(json);
    const JsonPtr root(cJSON_ParseWithLengthOpts(text.c_str(), text.size() + 1, nullptr, 1));
    ManifestParse parse;
    if (!root) {
        parse.error = "not JSON";
        return parse;
    }
    if (!cJSON_IsObject(root.get())) {
        parse.error = "not a JSON object";
        return parse;
    }
    FirmwareManifest manifest;
    if (ReadManifest(root.get(), &manifest, &parse.error)) {
        parse.manifest = std::move(manifest);
    }
    return parse;
}

std::string NormalizeBaseUrl(std::string base) {
    if (base.empty() || base.back() != '/') base += '/';
    return base;
}

std::string ManifestUrl(const std::string& base, const std::string& version) {
    return base + "download/fw-v" + version + "/stable.json";
}

std::string FirmwareUrl(const std::string& base, const FirmwareManifest& m) { return base + "download/" + m.path; }
