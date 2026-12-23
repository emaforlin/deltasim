// stable.json as the exporter reads it (#128, #213): what tools/release_fw.py
// writes parses, and each missing or unusable field is refused with its own line.
// Also the URLs built from it and the GUI's --update-url.

#include <unity.h>

#include <map>
#include <string>
#include <vector>

#include "firmware_manifest.h"
#include "update_args.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

const std::string kSha(64, 'a');

/* One field per entry, as JSON text, so a test can drop or replace any of them. */
std::map<std::string, std::string> Fields() {
    return {
        {"product", "\"firmware\""},
        {"version", "\"1.4.0\""},
        {"protocol", "{\"major\": 1, \"minor\": 2}"},
        {"layout", "2"},
        {"path", "\"fw-v1.4.0/fw.bin\""},
        {"sha256", "\"" + kSha + "\""},
        {"size", "1234567"},
    };
}

std::string Json(const std::map<std::string, std::string>& fields) {
    std::string json = "{";
    for (const auto& [key, value] : fields) {
        if (json.size() > 1) json += ",";
        json += "\"" + key + "\": " + value;
    }
    return json + "}";
}

std::string With(const char* key, const std::string& value) {
    auto fields = Fields();
    fields[key] = value;
    return Json(fields);
}

void Refused(const std::string& json, const std::string& error) {
    const ManifestParse parse = ParseFirmwareManifest(json);
    TEST_ASSERT_FALSE_MESSAGE(parse.manifest.has_value(), json.c_str());
    TEST_ASSERT_EQUAL_STRING(error.c_str(), parse.error.c_str());
}

}  // namespace

/* The layout of make_manifest() + manifest_bytes() in tools/release_fw.py. */
void test_what_release_fw_writes_parses(void) {
    const std::string json =
        "{\n"
        "  \"product\": \"firmware\",\n"
        "  \"version\": \"1.4.0\",\n"
        "  \"protocol\": {\n"
        "    \"major\": 1,\n"
        "    \"minor\": 3\n"
        "  },\n"
        "  \"layout\": 2,\n"
        "  \"path\": \"fw-v1.4.0/fw.bin\",\n"
        "  \"sha256\": \"" +
        std::string(64, 'A') +
        "\",\n"
        "  \"size\": 4194304,\n"
        "  \"released\": \"2026-12-14T10:00:00Z\"\n"
        "}\n";
    const ManifestParse parse = ParseFirmwareManifest(json);
    TEST_ASSERT_TRUE_MESSAGE(parse.manifest.has_value(), parse.error.c_str());
    TEST_ASSERT_TRUE(parse.error.empty());
    const FirmwareManifest& m = *parse.manifest;
    TEST_ASSERT_EQUAL_STRING("1.4.0", m.version.c_str());
    TEST_ASSERT_EQUAL_UINT8(1, m.proto_major);
    TEST_ASSERT_EQUAL_UINT8(3, m.proto_minor);
    TEST_ASSERT_EQUAL_UINT8(2, m.layout);
    TEST_ASSERT_EQUAL_STRING("fw-v1.4.0/fw.bin", m.path.c_str());
    TEST_ASSERT_EQUAL_STRING(kSha.c_str(), m.sha256.c_str());  // stored in lower case
    TEST_ASSERT_EQUAL_UINT32(4194304, m.size);
}

void test_each_missing_field_is_named(void) {
    for (const auto& [key, value] : Fields()) {
        auto fields = Fields();
        fields.erase(key);
        Refused(Json(fields), "\"" + key + "\" is missing");
    }
    Refused(With("protocol", "{\"minor\": 2}"), "\"protocol.major\" is missing");
    Refused(With("protocol", "{\"major\": 1}"), "\"protocol.minor\" is missing");
}

void test_another_product_is_refused(void) {
    Refused(With("product", "\"exporter\""), "\"product\" is \"exporter\", not \"firmware\"");
    Refused(With("product", "1"), "\"product\" is not a string");
    /* The error stays one line whatever the manifest says. */
    Refused(With("product", "\"a\\nb\""), "\"product\" is \"a?b\", not \"firmware\"");
}

void test_what_is_not_a_json_object_is_refused(void) {
    Refused("<html>404</html>", "not JSON");
    Refused("", "not JSON");
    Refused(Json(Fields()) + "x", "not JSON");
    Refused("[1, 2]", "not a JSON object");
}

void test_the_version_must_be_a_release(void) {
    for (const char* version : {"\"1.4.0-rc.1\"", "\"v1.4.0\"", "\"01.4.0\"", "\"1.4.0+abc\"", "14"}) {
        Refused(With("version", version), "\"version\" is not a release X.Y.Z");
    }
}

void test_the_path_must_be_the_versions_own(void) {
    Refused(With("path", "\"fw-v1.3.0/fw.bin\""), "\"path\" is \"fw-v1.3.0/fw.bin\", not \"fw-v1.4.0/fw.bin\"");
    /* The layout of the AWS bucket, before #213. */
    Refused(With("path", "\"firmware/1.4.0/fw.bin\""),
            "\"path\" is \"firmware/1.4.0/fw.bin\", not \"fw-v1.4.0/fw.bin\"");
    Refused(With("path", "\"fw-v1.4.0/stable.json\""),
            "\"path\" is \"fw-v1.4.0/stable.json\", not \"fw-v1.4.0/fw.bin\"");
    Refused(With("path", "\"../fw-v1.4.0/fw.bin\""),
            "\"path\" is \"../fw-v1.4.0/fw.bin\", not \"fw-v1.4.0/fw.bin\"");
    Refused(With("path", "\"https://elsewhere/fw.bin\""),
            "\"path\" is \"https://elsewhere/fw.bin\", not \"fw-v1.4.0/fw.bin\"");
}

void test_the_sha256_must_be_64_hex_digits(void) {
    for (const std::string& sha : {std::string(63, 'a'), std::string(65, 'a'), std::string(63, 'a') + "g"}) {
        Refused(With("sha256", "\"" + sha + "\""), "\"sha256\" is not 64 hex digits");
    }
}

void test_numbers_out_of_range_are_refused(void) {
    const std::string size = "\"size\" is not an integer from 1 to 4194304";
    Refused(With("size", "0"), size);
    Refused(With("size", "4194305"), size);
    Refused(With("size", "1.5"), size);
    Refused(With("size", "\"12\""), size);
    Refused(With("protocol", "{\"major\": 256, \"minor\": 2}"), "\"protocol.major\" is not an integer from 0 to 255");
    Refused(With("protocol", "{\"major\": 1, \"minor\": -1}"), "\"protocol.minor\" is not an integer from 0 to 255");
    Refused(With("protocol", "2"), "\"protocol\" is not an object");
    Refused(With("layout", "256"), "\"layout\" is not an integer from 0 to 255");
}

void test_urls(void) {
    TEST_ASSERT_EQUAL_STRING("http://h/x/", NormalizeBaseUrl("http://h/x").c_str());
    TEST_ASSERT_EQUAL_STRING("http://h/x/", NormalizeBaseUrl("http://h/x/").c_str());
    TEST_ASSERT_EQUAL_STRING("https://github.com/emaforlin/simracing_dash/releases/", kDefaultUpdateBaseUrl);
    TEST_ASSERT_EQUAL_STRING("https://github.com/emaforlin/simracing_dash/releases/latest/download/stable.json",
                             ManifestUrl(kDefaultUpdateBaseUrl).c_str());
    TEST_ASSERT_EQUAL_STRING("http://h/latest/download/stable.json", ManifestUrl("http://h/").c_str());
    const ManifestParse parse = ParseFirmwareManifest(Json(Fields()));
    TEST_ASSERT_TRUE(parse.manifest.has_value());
    TEST_ASSERT_EQUAL_STRING("https://github.com/emaforlin/simracing_dash/releases/download/fw-v1.4.0/fw.bin",
                             FirmwareUrl(kDefaultUpdateBaseUrl, *parse.manifest).c_str());
    TEST_ASSERT_EQUAL_STRING("http://h/download/fw-v1.4.0/fw.bin", FirmwareUrl("http://h/", *parse.manifest).c_str());
}

void test_update_url_argument(void) {
    const UpdateArgs good = ParseUpdateArgs({"--update-url", "http://127.0.0.1:8000"});
    TEST_ASSERT_TRUE(good.warnings.empty());
    TEST_ASSERT_TRUE(good.base_url.has_value());
    TEST_ASSERT_EQUAL_STRING("http://127.0.0.1:8000/", good.base_url->c_str());

    const UpdateArgs none = ParseUpdateArgs({});
    TEST_ASSERT_TRUE(none.warnings.empty());
    TEST_ASSERT_FALSE(none.base_url.has_value());
}

void test_bad_arguments_warn_and_keep_the_default(void) {
    struct Case {
        std::vector<std::string> args;
        const char* warning;
    };
    const Case cases[] = {
        {{"--update-url"}, "--update-url needs a base address, e.g. --update-url http://127.0.0.1:8000/"},
        {{"--update-url", "ftp://h/"}, "--update-url must start with http:// or https://: ftp://h/"},
        {{"--verbose"}, "Unknown argument: --verbose"},
    };
    for (const Case& c : cases) {
        const UpdateArgs parsed = ParseUpdateArgs(c.args);
        TEST_ASSERT_FALSE(parsed.base_url.has_value());
        TEST_ASSERT_EQUAL_size_t(1, parsed.warnings.size());
        TEST_ASSERT_EQUAL_STRING(c.warning, parsed.warnings[0].c_str());
    }
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_what_release_fw_writes_parses);
    RUN_TEST(test_each_missing_field_is_named);
    RUN_TEST(test_another_product_is_refused);
    RUN_TEST(test_what_is_not_a_json_object_is_refused);
    RUN_TEST(test_the_version_must_be_a_release);
    RUN_TEST(test_the_path_must_be_the_versions_own);
    RUN_TEST(test_the_sha256_must_be_64_hex_digits);
    RUN_TEST(test_numbers_out_of_range_are_refused);
    RUN_TEST(test_urls);
    RUN_TEST(test_update_url_argument);
    RUN_TEST(test_bad_arguments_warn_and_keep_the_default);
    return UNITY_END();
}
