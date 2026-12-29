// GitHub's release list as the exporter reads it (#227): which entry is the newest
// firmware among other products' releases, drafts and pre-releases, what is not a
// list, and where the list is for a base.

#include <unity.h>

#include <algorithm>
#include <string>
#include <vector>

#include "firmware_manifest.h"
#include "firmware_releases.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

/* An entry of the list, with the fields the exporter reads. */
std::string Entry(const std::string &tag, bool draft = false, bool prerelease = false) {
	return "{\"tag_name\": \"" + tag + "\", \"draft\": " + (draft ? "true" : "false") +
		   ", \"prerelease\": " + (prerelease ? "true" : "false") + "}";
}

std::string List(const std::vector<std::string> &entries) {
	std::string json = "[";
	for (const std::string &entry : entries) {
		if (json.size() > 1)
			json += ",";
		json += entry;
	}
	return json + "]";
}

std::vector<Release> Parsed(const std::string &json) {
	const ReleaseListParse parse = ParseReleaseList(json);
	TEST_ASSERT_TRUE_MESSAGE(parse.releases.has_value(), parse.error.c_str());
	TEST_ASSERT_TRUE(parse.error.empty());
	return *parse.releases;
}

void Newest(const std::vector<Release> &releases, const char *version) {
	const std::optional<std::string> newest = NewestFirmwareVersion(releases);
	TEST_ASSERT_TRUE(newest.has_value());
	TEST_ASSERT_EQUAL_STRING(version, newest->c_str());
}

void Refused(const std::string &json, const char *error) {
	const ReleaseListParse parse = ParseReleaseList(json);
	TEST_ASSERT_FALSE_MESSAGE(parse.releases.has_value(), json.c_str());
	TEST_ASSERT_EQUAL_STRING(error, parse.error.c_str());
}

} // namespace

void test_other_products_are_ignored(void) {
	Newest(Parsed(List({Entry("companion-v9.0.0"), Entry("fw-v1.4.0")})), "1.4.0");
}

void test_versions_compare_as_numbers(void) {
	std::vector<Release> releases = Parsed(List({Entry("fw-v0.9.0"), Entry("fw-v0.10.0"), Entry("fw-v0.2.0")}));
	Newest(releases, "0.10.0");
	std::reverse(releases.begin(), releases.end());
	Newest(releases, "0.10.0");
}

void test_drafts_and_pre_releases_are_skipped(void) {
	Newest(Parsed(List({Entry("fw-v3.0.0", true, false), Entry("fw-v2.0.0", false, true),
						"{\"tag_name\": \"fw-v4.0.0\"}", "{\"tag_name\": \"fw-v5.0.0\", \"draft\": false}",
						"{\"tag_name\": \"fw-v6.0.0\", \"prerelease\": false}", Entry("fw-v1.4.0")})),
		   "1.4.0");
}

void test_malformed_tags_are_skipped(void) {
	std::vector<std::string> entries;
	for (const char *tag : {"fw-v9", "fw-v9.0", "fw-v09.0.0", "fw-v9.0.0-rc.1", "fw-v9.0.0+x", "v9.0.0",
							"FW-v9.0.0", ""}) {
		entries.push_back(Entry(tag));
	}
	entries.push_back("{\"tag_name\": 9, \"draft\": false, \"prerelease\": false}");
	entries.push_back("3");
	entries.push_back("null");
	entries.push_back(Entry("fw-v1.4.0"));
	const std::vector<Release> releases = Parsed(List(entries));
	TEST_ASSERT_EQUAL_size_t(entries.size(), releases.size()); // each counts towards the page's size
	Newest(releases, "1.4.0");
}

void test_no_firmware_release(void) {
	TEST_ASSERT_FALSE(NewestFirmwareVersion(Parsed("[]")).has_value());
	TEST_ASSERT_FALSE(NewestFirmwareVersion(Parsed(List({Entry("companion-v1.0.0")}))).has_value());
}

void test_what_is_not_a_list_is_refused(void) {
	Refused("<html>", "not JSON");
	Refused("", "not JSON");
	Refused("[]x", "not JSON");
	Refused("{\"message\": \"API rate limit exceeded\"}", "not a list of releases");
}

void test_release_list_urls(void) {
	TEST_ASSERT_EQUAL_STRING("https://api.github.com/repos/emaforlin/deltasim/releases?per_page=100&page=1",
							 ReleaseListUrl(kDefaultUpdateBaseUrl, 1).c_str());
	TEST_ASSERT_EQUAL_STRING("http://h/releases.json?per_page=100&page=2", ReleaseListUrl("http://h/", 2).c_str());
	TEST_ASSERT_EQUAL_STRING("https://api.github.com/repos/someone/fork/releases?per_page=100&page=1",
							 ReleaseListUrl("https://github.com/someone/fork/releases/", 1).c_str());
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_other_products_are_ignored);
	RUN_TEST(test_versions_compare_as_numbers);
	RUN_TEST(test_drafts_and_pre_releases_are_skipped);
	RUN_TEST(test_malformed_tags_are_skipped);
	RUN_TEST(test_no_firmware_release);
	RUN_TEST(test_what_is_not_a_list_is_refused);
	RUN_TEST(test_release_list_urls);
	return UNITY_END();
}
