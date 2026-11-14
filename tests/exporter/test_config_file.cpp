/**
 * Host tests for the exporter's settings file (app/config/config_file.cpp).
 *
 * The parser is pure, so most cases feed it JSON text directly. The file
 * cases write real files under the system temp directory, including the
 * tmp + rename that replaces an existing file.
 */

#include <unity.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include "app/config/config_file.h"
#include "app/console/console_commands.h"

namespace fs = std::filesystem;

static fs::path g_dir;

void setUp(void) {
    g_dir = fs::temp_directory_path() / "simracing_dash_test_config_file";
    fs::remove_all(g_dir);
}
void tearDown(void) { fs::remove_all(g_dir); }

/* ── Helpers ─────────────────────────────────────────────────────────────── */

static SavedConfig a_full_config(void) {
    SavedConfig config;
    config.exporter.port = "COM3";
    config.exporter.game = GameChoice::kIRacing;
    config.exporter.record_path = "C:\\sessions\\spa.trec";
    config.exporter.bindings.key_next = "F9";
    config.exporter.bindings.key_prev = "PAGEDOWN";
    config.exporter.bindings.button_next = 5;
    config.exporter.bindings.button_prev = 32;
    config.exporter.bindings.joystick = 2;
    config.recent_skins = {"test_skin", "mvp"};
    config.record_enabled = true;
    config.autostart_streaming = true;
    config.window.has_position = true;
    config.window.x = -1200; /* a monitor left of the primary one */
    config.window.y = 40;
    config.window.width = 800;
    config.window.height = 600;
    return config;
}

static void assert_same(const SavedConfig& expected, const SavedConfig& actual) {
    TEST_ASSERT_EQUAL_STRING(expected.exporter.port.c_str(), actual.exporter.port.c_str());
    TEST_ASSERT_EQUAL_INT(static_cast<int>(expected.exporter.game), static_cast<int>(actual.exporter.game));
    TEST_ASSERT_EQUAL_STRING(expected.exporter.record_path.c_str(), actual.exporter.record_path.c_str());
    const ScreenBindings& eb = expected.exporter.bindings;
    const ScreenBindings& ab = actual.exporter.bindings;
    TEST_ASSERT_EQUAL_STRING(eb.key_next.c_str(), ab.key_next.c_str());
    TEST_ASSERT_EQUAL_STRING(eb.key_prev.c_str(), ab.key_prev.c_str());
    TEST_ASSERT_EQUAL_INT(eb.button_next, ab.button_next);
    TEST_ASSERT_EQUAL_INT(eb.button_prev, ab.button_prev);
    TEST_ASSERT_EQUAL_INT(eb.joystick, ab.joystick);
    TEST_ASSERT_EQUAL_size_t(expected.recent_skins.size(), actual.recent_skins.size());
    for (size_t i = 0; i < expected.recent_skins.size(); i++) {
        TEST_ASSERT_EQUAL_STRING(expected.recent_skins[i].c_str(), actual.recent_skins[i].c_str());
    }
    TEST_ASSERT_EQUAL(expected.record_enabled, actual.record_enabled);
    TEST_ASSERT_EQUAL(expected.autostart_streaming, actual.autostart_streaming);
    TEST_ASSERT_EQUAL(expected.window.has_position, actual.window.has_position);
    if (expected.window.has_position) {
        TEST_ASSERT_EQUAL_INT(expected.window.x, actual.window.x);
        TEST_ASSERT_EQUAL_INT(expected.window.y, actual.window.y);
    }
    TEST_ASSERT_EQUAL_INT(expected.window.width, actual.window.width);
    TEST_ASSERT_EQUAL_INT(expected.window.height, actual.window.height);
}

/* Parse `json`; expect exactly `warnings` warnings. */
static SavedConfig parse(const char* json, size_t warnings) {
    ConfigLoad load = ConfigFromJson(json);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(warnings, load.warnings.size(), json);
    return load.config;
}

/* ── Round trip and defaults ─────────────────────────────────────────────── */

void test_round_trip(void) {
    const SavedConfig config = a_full_config();
    ConfigLoad load = ConfigFromJson(ConfigToJson(config));
    TEST_ASSERT_EQUAL_size_t(0, load.warnings.size());
    assert_same(config, load.config);
}

void test_defaults_round_trip(void) {
    ConfigLoad load = ConfigFromJson(ConfigToJson(SavedConfig{}));
    TEST_ASSERT_EQUAL_size_t(0, load.warnings.size());
    assert_same(SavedConfig{}, load.config);
}

/* Missing fields are what an older file looks like: defaults, no warnings. */
void test_empty_object_is_all_defaults(void) { assert_same(SavedConfig{}, parse("{}", 0)); }

void test_missing_version_is_taken_as_current(void) {
    SavedConfig config = parse("{\"port\": \"COM7\"}", 0);
    TEST_ASSERT_EQUAL_STRING("COM7", config.exporter.port.c_str());
}

/* ── Whole-file failures ─────────────────────────────────────────────────── */

void test_broken_json_is_all_defaults(void) {
    assert_same(SavedConfig{}, parse("{\"port\": \"COM3\",", 1));
    assert_same(SavedConfig{}, parse("", 1));
    assert_same(SavedConfig{}, parse("[1, 2]", 1));
}

/* A newer format is ignored as a whole rather than half-understood. */
void test_other_version_is_all_defaults(void) {
    assert_same(SavedConfig{}, parse("{\"version\": 2, \"port\": \"COM3\"}", 1));
    assert_same(SavedConfig{}, parse("{\"version\": \"1\", \"port\": \"COM3\"}", 1));
}

/* ── Field by field ──────────────────────────────────────────────────────── */

/* A bad field costs that field only: the good ones next to it survive. */
void test_bad_field_keeps_the_rest(void) {
    SavedConfig config = parse("{\"port\": 5, \"game\": \"acc\"}", 1);
    TEST_ASSERT_EQUAL_STRING("", config.exporter.port.c_str());
    TEST_ASSERT_EQUAL_INT(static_cast<int>(GameChoice::kAcc), static_cast<int>(config.exporter.game));
}

void test_game(void) {
    TEST_ASSERT_EQUAL_INT(static_cast<int>(GameChoice::kIRacing),
                          static_cast<int>(parse("{\"game\": \"iracing\"}", 0).exporter.game));
    TEST_ASSERT_EQUAL_INT(static_cast<int>(GameChoice::kAc1),
                          static_cast<int>(parse("{\"game\": \"ac1\"}", 0).exporter.game));
    TEST_ASSERT_EQUAL_INT(static_cast<int>(GameChoice::kAuto),
                          static_cast<int>(parse("{\"game\": \"rf2\"}", 1).exporter.game));
    TEST_ASSERT_EQUAL_INT(static_cast<int>(GameChoice::kAuto),
                          static_cast<int>(parse("{\"game\": \"ACC\"}", 1).exporter.game));
}

/* Every choice is saved under its own name and loads back as itself. */
void test_every_game_round_trips(void) {
    const GameChoice games[] = {GameChoice::kAuto, GameChoice::kAcc, GameChoice::kAc1, GameChoice::kIRacing};
    for (GameChoice game : games) {
        SavedConfig config;
        config.exporter.game = game;
        ConfigLoad load = ConfigFromJson(ConfigToJson(config));
        TEST_ASSERT_EQUAL_size_t(0, load.warnings.size());
        TEST_ASSERT_EQUAL_INT(static_cast<int>(game), static_cast<int>(load.config.exporter.game));
    }
}

/* Keys are saved by name and come back in KeyName()'s spelling. */
void test_keys_are_normalised(void) {
    SavedConfig config = parse("{\"bindings\": {\"key_next\": \"f9\", \"key_prev\": \"pgdn\"}}", 0);
    TEST_ASSERT_EQUAL_STRING("F9", config.exporter.bindings.key_next.c_str());
    TEST_ASSERT_EQUAL_STRING("PAGEDOWN", config.exporter.bindings.key_prev.c_str());

    config = parse("{\"bindings\": {\"key_next\": \"0x0d\"}}", 0);
    TEST_ASSERT_EQUAL_STRING("0x0D", config.exporter.bindings.key_next.c_str());
}

void test_bad_bindings(void) {
    SavedConfig config = parse(
        "{\"bindings\": {\"key_next\": \"F99\", \"key_prev\": 7, \"button_next\": 33,"
        " \"button_prev\": 2.5, \"joystick\": 16}}",
        5);
    assert_same(SavedConfig{}, config);

    parse("{\"bindings\": [\"F9\"]}", 1);
    TEST_ASSERT_EQUAL_INT(-1, parse("{\"bindings\": {\"joystick\": -1}}", 0).exporter.bindings.joystick);
    TEST_ASSERT_EQUAL_INT(0, parse("{\"bindings\": {\"button_next\": 0}}", 0).exporter.bindings.button_next);
}

void test_recent_skins_from_file(void) {
    SavedConfig config = parse("{\"recent_skins\": [\"dark\", \"mvp\", \"dark\"]}", 0);
    TEST_ASSERT_EQUAL_size_t(2, config.recent_skins.size()); /* the duplicate is dropped */
    TEST_ASSERT_EQUAL_STRING("dark", config.recent_skins[0].c_str());
    TEST_ASSERT_EQUAL_STRING("mvp", config.recent_skins[1].c_str());

    const std::string too_long(kConsoleSkinNameMax + 1, 'a');
    config = parse(("{\"recent_skins\": [\"\", 4, \"" + too_long + "\", \"ok\"]}").c_str(), 3);
    TEST_ASSERT_EQUAL_size_t(1, config.recent_skins.size());
    TEST_ASSERT_EQUAL_STRING("ok", config.recent_skins[0].c_str());

    config = parse("{\"recent_skins\": [\"1\",\"2\",\"3\",\"4\",\"5\",\"6\",\"7\",\"8\",\"9\"]}", 1);
    TEST_ASSERT_EQUAL_size_t(kMaxRecentSkins, config.recent_skins.size());
    TEST_ASSERT_EQUAL_STRING("8", config.recent_skins.back().c_str());

    parse("{\"recent_skins\": \"dark\"}", 1);
}

void test_window(void) {
    SavedConfig config = parse("{\"window\": {\"x\": 10, \"width\": 900}}", 0);
    TEST_ASSERT_FALSE(config.window.has_position); /* half a position is none */
    TEST_ASSERT_EQUAL_INT(900, config.window.width);

    config = parse("{\"window\": {\"width\": 100, \"height\": 50}}", 2);
    TEST_ASSERT_EQUAL_INT(WindowPlacement{}.width, config.window.width);
    TEST_ASSERT_EQUAL_INT(WindowPlacement{}.height, config.window.height);

    TEST_ASSERT_FALSE(parse("{\"window\": {\"x\": 1e9, \"y\": 0}}", 1).window.has_position);
}

void test_autostart(void) {
    TEST_ASSERT_TRUE(parse("{\"autostart_streaming\": true}", 0).autostart_streaming);
    TEST_ASSERT_FALSE(parse("{\"autostart_streaming\": 1}", 1).autostart_streaming);
    TEST_ASSERT_TRUE(parse("{\"record_enabled\": true}", 0).record_enabled);
    TEST_ASSERT_FALSE(parse("{\"record_enabled\": \"yes\"}", 1).record_enabled);
}

/* ── AddRecentSkin ───────────────────────────────────────────────────────── */

void test_add_recent_skin(void) {
    SavedConfig config;
    TEST_ASSERT_TRUE(AddRecentSkin(config, "a"));
    TEST_ASSERT_TRUE(AddRecentSkin(config, "b"));
    TEST_ASSERT_TRUE(AddRecentSkin(config, "a")); /* moves to the front, no duplicate */
    TEST_ASSERT_EQUAL_size_t(2, config.recent_skins.size());
    TEST_ASSERT_EQUAL_STRING("a", config.recent_skins[0].c_str());
    TEST_ASSERT_EQUAL_STRING("b", config.recent_skins[1].c_str());

    for (int i = 0; i < 10; i++) AddRecentSkin(config, "skin" + std::to_string(i));
    TEST_ASSERT_EQUAL_size_t(kMaxRecentSkins, config.recent_skins.size());
    TEST_ASSERT_EQUAL_STRING("skin9", config.recent_skins.front().c_str());

    TEST_ASSERT_FALSE(AddRecentSkin(config, ""));
    TEST_ASSERT_FALSE(AddRecentSkin(config, std::string(kConsoleSkinNameMax + 1, 'x')));
    TEST_ASSERT_EQUAL_STRING("skin9", config.recent_skins.front().c_str());
}

/* ── Files ───────────────────────────────────────────────────────────────── */

void test_missing_file_is_a_first_run(void) {
    ConfigLoad load = LoadConfigFile(g_dir / "nope.json");
    TEST_ASSERT_EQUAL_size_t(0, load.warnings.size());
    assert_same(SavedConfig{}, load.config);
}

void test_save_creates_the_directory_and_loads_back(void) {
    const fs::path path = g_dir / "nested" / "exporter.json";
    const SavedConfig config = a_full_config();
    TEST_ASSERT_TRUE(SaveConfigFile(path, config));
    TEST_ASSERT_FALSE(fs::exists(path.string() + ".tmp"));

    ConfigLoad load = LoadConfigFile(path);
    TEST_ASSERT_EQUAL_size_t(0, load.warnings.size());
    assert_same(config, load.config);
}

/* The rename must replace the previous file, on Windows too. */
void test_save_overwrites(void) {
    const fs::path path = g_dir / "exporter.json";
    SavedConfig first;
    first.exporter.port = "COM1";
    TEST_ASSERT_TRUE(SaveConfigFile(path, first));

    SavedConfig second;
    second.exporter.port = "COM2";
    TEST_ASSERT_TRUE(SaveConfigFile(path, second));

    TEST_ASSERT_EQUAL_STRING("COM2", LoadConfigFile(path).config.exporter.port.c_str());
}

void test_corrupt_file_loads_defaults_with_a_warning(void) {
    fs::create_directories(g_dir);
    const fs::path path = g_dir / "exporter.json";
    std::ofstream(path) << "{ not json";
    ConfigLoad load = LoadConfigFile(path);
    TEST_ASSERT_EQUAL_size_t(1, load.warnings.size());
    assert_same(SavedConfig{}, load.config);
}

/* ── car_skins ───────────────────────────────────────────────────────────── */

void test_car_skins_round_trip(void) {
    SavedConfig config = a_full_config();
    config.exporter.car_skins = {{"acc:ferrari_488_gt3", "gt3_red"}, {"ir:fia_f4", "f4"}};
    const std::string json = ConfigToJson(config);
    TEST_ASSERT_NOT_NULL(strstr(json.c_str(), "\"car_skins\""));

    ConfigLoad load = ConfigFromJson(json);
    TEST_ASSERT_EQUAL_size_t(0, load.warnings.size());
    TEST_ASSERT_EQUAL_size_t(2, load.config.exporter.car_skins.size());
    TEST_ASSERT_EQUAL_STRING("gt3_red", load.config.exporter.car_skins.at("acc:ferrari_488_gt3").c_str());
    TEST_ASSERT_EQUAL_STRING("f4", load.config.exporter.car_skins.at("ir:fia_f4").c_str());
}

void test_car_skins_absent_or_empty_is_off_without_a_warning(void) {
    TEST_ASSERT_TRUE(parse("{}", 0).exporter.car_skins.empty());
    TEST_ASSERT_TRUE(parse("{\"car_skins\": {}}", 0).exporter.car_skins.empty());
    ConfigLoad missing = LoadConfigFile(g_dir / "missing.json");
    TEST_ASSERT_TRUE(missing.config.exporter.car_skins.empty());
    TEST_ASSERT_EQUAL_size_t(0, missing.warnings.size());
}

void test_car_skins_not_an_object_is_empty_with_a_warning(void) {
    TEST_ASSERT_TRUE(parse("{\"car_skins\": [\"a\"]}", 1).exporter.car_skins.empty());
    TEST_ASSERT_TRUE(parse("{\"car_skins\": \"a\"}", 1).exporter.car_skins.empty());
}

void test_car_skins_skips_unusable_entries(void) {
    const std::string too_long(33, 'x');
    const std::string json = "{\"car_skins\": {\"acc:a\": 5, \"acc:b\": \"\", \"acc:c\": \"" + too_long +
                             "\", \"ir:d\": \"ok\", \"acc:e\": \"also_ok\"}}";
    SavedConfig config = parse(json.c_str(), 3);
    TEST_ASSERT_EQUAL_size_t(2, config.exporter.car_skins.size());
    TEST_ASSERT_EQUAL_STRING("ok", config.exporter.car_skins.at("ir:d").c_str());
    TEST_ASSERT_EQUAL_STRING("also_ok", config.exporter.car_skins.at("acc:e").c_str());
}

void test_car_skins_skips_keys_that_could_never_match(void) {
    /* No game prefix, and a second spelling of a key already mapped. */
    SavedConfig config =
        parse("{\"car_skins\": {\"ferrari_488_gt3\": \"a\", \"acc:x\": \"first\", \"ACC:X\": \"second\"}}", 2);
    TEST_ASSERT_EQUAL_size_t(1, config.exporter.car_skins.size());
    TEST_ASSERT_EQUAL_STRING("first", config.exporter.car_skins.at("acc:x").c_str());
}

void test_car_skins_load_from_a_file(void) {
    fs::create_directories(g_dir);
    const fs::path path = g_dir / "exporter.json";
    std::ofstream(path) << "{\"car_skins\": {\"acc:a\": \"x\", \"ir:b\": 7}}";
    ConfigLoad load = LoadConfigFile(path);
    TEST_ASSERT_EQUAL_size_t(1, load.warnings.size());
    TEST_ASSERT_EQUAL_size_t(1, load.config.exporter.car_skins.size());
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_round_trip);
    RUN_TEST(test_defaults_round_trip);
    RUN_TEST(test_empty_object_is_all_defaults);
    RUN_TEST(test_missing_version_is_taken_as_current);
    RUN_TEST(test_broken_json_is_all_defaults);
    RUN_TEST(test_other_version_is_all_defaults);
    RUN_TEST(test_bad_field_keeps_the_rest);
    RUN_TEST(test_game);
    RUN_TEST(test_every_game_round_trips);
    RUN_TEST(test_keys_are_normalised);
    RUN_TEST(test_bad_bindings);
    RUN_TEST(test_recent_skins_from_file);
    RUN_TEST(test_window);
    RUN_TEST(test_autostart);
    RUN_TEST(test_add_recent_skin);
    RUN_TEST(test_missing_file_is_a_first_run);
    RUN_TEST(test_save_creates_the_directory_and_loads_back);
    RUN_TEST(test_save_overwrites);
    RUN_TEST(test_corrupt_file_loads_defaults_with_a_warning);
    RUN_TEST(test_car_skins_round_trip);
    RUN_TEST(test_car_skins_absent_or_empty_is_off_without_a_warning);
    RUN_TEST(test_car_skins_not_an_object_is_empty_with_a_warning);
    RUN_TEST(test_car_skins_skips_unusable_entries);
    RUN_TEST(test_car_skins_skips_keys_that_could_never_match);
    RUN_TEST(test_car_skins_load_from_a_file);
    return UNITY_END();
}
