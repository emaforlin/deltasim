// A partial change of the settings (#230): the members given change and the rest
// stay, and one unusable or unknown member changes nothing.

#include <unity.h>

#include <string>

#include "config_file.h"
#include "config_patch.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

SavedConfig Current() {
	SavedConfig config;
	config.exporter.port = "COM3";
	config.exporter.game = GameChoice::kAcc;
	config.exporter.bindings.key_next = "F9";
	config.exporter.bindings.key_prev = "F10";
	config.exporter.bindings.button_next = 3;
	config.exporter.car_skins = {{"acc:1", "gt3"}, {"acc:2", "gt4"}};
	config.recent_skins = {"gt3"};
	config.autostart_streaming = true;
	return config;
}

/* The patch is refused, and the settings are the current ones. */
void Refused(const char *patch, const char *error) {
	const ConfigPatch result = PatchConfig(Current(), patch);
	TEST_ASSERT_EQUAL_STRING_MESSAGE(error, result.error.c_str(), patch);
	TEST_ASSERT_TRUE_MESSAGE(result.error.find("using the default") == std::string::npos, patch);
	TEST_ASSERT_EQUAL_STRING_MESSAGE(ConfigToJson(Current()).c_str(), ConfigToJson(result.config).c_str(), patch);
}

} // namespace

void test_one_member_changes_and_the_rest_stay(void) {
	const ConfigPatch result = PatchConfig(Current(), R"({"port":"COM5"})");
	TEST_ASSERT_EQUAL_STRING("", result.error.c_str());
	SavedConfig expected = Current();
	expected.exporter.port = "COM5";
	TEST_ASSERT_EQUAL_STRING(ConfigToJson(expected).c_str(), ConfigToJson(result.config).c_str());
}

void test_bindings_merge_and_an_empty_key_unbinds(void) {
	const ConfigPatch result = PatchConfig(Current(), R"({"bindings":{"key_next":"","button_prev":4}})");
	TEST_ASSERT_EQUAL_STRING("", result.error.c_str());
	SavedConfig expected = Current();
	expected.exporter.bindings.key_next = "";
	expected.exporter.bindings.button_prev = 4;
	TEST_ASSERT_EQUAL_STRING(ConfigToJson(expected).c_str(), ConfigToJson(result.config).c_str());
}

void test_car_skins_are_replaced_whole(void) {
	const ConfigPatch result = PatchConfig(Current(), R"({"car_skins":{"ir:x":"dark"}})");
	TEST_ASSERT_EQUAL_STRING("", result.error.c_str());
	TEST_ASSERT_EQUAL_size_t(1, result.config.exporter.car_skins.size());
	TEST_ASSERT_EQUAL_STRING("dark", result.config.exporter.car_skins.at("ir:x").c_str());
}

void test_what_cannot_be_used_is_refused(void) {
	Refused(R"({"game":"f1"})", "game: expected auto, acc or iracing, got 'f1'");
	Refused(R"({"bindings":{"button_next":33}})", "bindings.button_next: expected a whole number from 0 to 32");
	Refused(R"({"volume":3})", "unknown setting 'volume'");
	Refused(R"({"bindings":{"key_up":"F1"}})", "unknown setting 'bindings.key_up'");
	Refused(R"({"version":1})", "unknown setting 'version'");
	Refused(R"({"bindings":3})", "bindings: expected an object");
	Refused("[]", "the settings must be an object");
}

void test_one_bad_member_changes_nothing(void) {
	Refused(R"({"port":"COM9","check_updates":"no"})", "check_updates: expected true or false");
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_one_member_changes_and_the_rest_stay);
	RUN_TEST(test_bindings_merge_and_an_empty_key_unbinds);
	RUN_TEST(test_car_skins_are_replaced_whole);
	RUN_TEST(test_what_cannot_be_used_is_refused);
	RUN_TEST(test_one_bad_member_changes_nothing);
	return UNITY_END();
}
