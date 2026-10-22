/**
 * Host tests for CarSkinSwitcher (app/config/car_skin_map.cpp): key building,
 * lookup and change detection. The session is not involved; the cases feed
 * car ids straight in, the way ExporterSession::Tick() does.
 */

#include <unity.h>

#include <map>
#include <string>
#include <vector>

#include "car_skin_map.h"
#include "console_commands.h"

void setUp(void) {}
void tearDown(void) {}

static void assert_same_command(const PendingCommand &expected, const PendingCommand &actual) {
	TEST_ASSERT_EQUAL_INT(expected.cmd, actual.cmd);
	TEST_ASSERT_TRUE(expected.args == actual.args);
}

/* The ids fed in order; the commands that came out. */
static std::vector<PendingCommand> feed(CarSkinSwitcher &switcher, const char *game,
										const std::vector<std::string> &ids) {
	std::vector<PendingCommand> out;
	for (const std::string &id : ids) {
		if (auto command = switcher.Observe(game, id))
			out.push_back(*command);
	}
	return out;
}

void test_make_key(void) {
	TEST_ASSERT_EQUAL_STRING("acc:ferrari_488_gt3", CarSkinSwitcher::MakeKey("acc", "ferrari_488_gt3").c_str());
	TEST_ASSERT_EQUAL_STRING("ir:fia_f4", CarSkinSwitcher::MakeKey("ir", "fia_f4").c_str());
	TEST_ASSERT_EQUAL_STRING("acc:ferrari_488_gt3", CarSkinSwitcher::MakeKey("ACC", "Ferrari_488_GT3").c_str());
}

void test_table_keys_match_case_insensitively(void) {
	CarSkinSwitcher switcher({{"ACC:Ferrari_488_GT3", "gt3_red"}});
	TEST_ASSERT_EQUAL_STRING("gt3_red", switcher.Resolve(CarSkinSwitcher::MakeKey("acc", "ferrari_488_gt3")).c_str());
}

void test_resolve_and_unmapped_default(void) {
	CarSkinSwitcher switcher({{"acc:ferrari_488_gt3", "gt3_red"}});
	TEST_ASSERT_EQUAL_STRING("gt3_red", switcher.Resolve("acc:ferrari_488_gt3").c_str());
	TEST_ASSERT_EQUAL_STRING("default", switcher.Resolve("ir:unknown_car").c_str());
}

void test_long_car_id_builds_and_finds_its_full_key(void) {
	const std::string id(40, 'a');
	CarSkinSwitcher switcher({{"acc:" + id, "long"}});
	const std::string key = CarSkinSwitcher::MakeKey("acc", id);
	TEST_ASSERT_EQUAL_size_t(44, key.size());
	TEST_ASSERT_EQUAL_STRING("long", switcher.Resolve(key).c_str());
}

void test_switches_on_first_id_and_each_change(void) {
	CarSkinSwitcher switcher({{"acc:a", "skin_a"}, {"acc:b", "skin_b"}});
	const auto commands = feed(switcher, "acc", {"A", "A", "B", "", "B", "A"});
	TEST_ASSERT_EQUAL_size_t(3, commands.size());
	assert_same_command(MakeSetSkin("skin_a"), commands[0]);
	assert_same_command(MakeSetSkin("skin_b"), commands[1]);
	assert_same_command(MakeSetSkin("skin_a"), commands[2]);
}

void test_unmapped_car_sends_default(void) {
	CarSkinSwitcher switcher({{"acc:a", "skin_a"}});
	const auto commands = feed(switcher, "acc", {"a", "b"});
	TEST_ASSERT_EQUAL_size_t(2, commands.size());
	assert_same_command(MakeSetSkin("skin_a"), commands[0]);
	assert_same_command(MakeSetSkin("default"), commands[1]);
}

void test_empty_table_never_switches(void) {
	CarSkinSwitcher switcher({});
	TEST_ASSERT_TRUE(switcher.Empty());
	TEST_ASSERT_EQUAL_size_t(0, feed(switcher, "acc", {"A", "B", "A"}).size());
}

void test_game_is_part_of_the_identity(void) {
	CarSkinSwitcher switcher({{"acc:a", "skin_a"}, {"ir:a", "skin_ir"}});
	TEST_ASSERT_TRUE(switcher.Observe("acc", "a").has_value());
	TEST_ASSERT_TRUE(switcher.Observe("ir", "a").has_value());
}

/* After the serial port comes back the session resets the switcher: the same
 * car must be sent again, since the dash may have missed it or rebooted. */
void test_reset_resends_the_same_car(void) {
	CarSkinSwitcher switcher({{"acc:a", "skin_a"}});
	TEST_ASSERT_EQUAL_size_t(1, feed(switcher, "acc", {"a", "a"}).size());
	switcher.Reset();
	const auto commands = feed(switcher, "acc", {"", "a", "a"});
	TEST_ASSERT_EQUAL_size_t(1, commands.size());
	assert_same_command(MakeSetSkin("skin_a"), commands[0]);
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_make_key);
	RUN_TEST(test_table_keys_match_case_insensitively);
	RUN_TEST(test_resolve_and_unmapped_default);
	RUN_TEST(test_long_car_id_builds_and_finds_its_full_key);
	RUN_TEST(test_switches_on_first_id_and_each_change);
	RUN_TEST(test_unmapped_car_sends_default);
	RUN_TEST(test_empty_table_never_switches);
	RUN_TEST(test_game_is_part_of_the_identity);
	RUN_TEST(test_reset_resends_the_same_car);
	return UNITY_END();
}
