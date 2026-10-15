/**
 * Host tests for the platform-free half of the exporter's screen bindings
 * (input_names.cpp): key names, button numbers and press detection.
 *
 * The Windows half only reads GetAsyncKeyState() / joyGetPosEx() and feeds the
 * result to PressDetector, so what decides behaviour is tested here.
 */

#include <unity.h>

#include "app/input/input_names.h"

void setUp(void) {}
void tearDown(void) {}

static int key(const char* name) {
    const std::optional<int> vk = ParseKeyName(name);
    TEST_ASSERT_TRUE_MESSAGE(vk.has_value(), name);
    return *vk;
}

static void assert_bad_key(const char* name) { TEST_ASSERT_FALSE_MESSAGE(ParseKeyName(name).has_value(), name); }

/* ── Key names ───────────────────────────────────────────────────────────── */

void test_function_keys(void) {
    TEST_ASSERT_EQUAL_INT(vk::kF1, key("F1"));
    TEST_ASSERT_EQUAL_INT(vk::kF1 + 8, key("F9"));
    TEST_ASSERT_EQUAL_INT(vk::kF24, key("F24"));
    assert_bad_key("F0");
    assert_bad_key("F25");
    assert_bad_key("F100");
}

void test_letters_and_digits_are_their_ascii_codes(void) {
    TEST_ASSERT_EQUAL_INT('A', key("A"));
    TEST_ASSERT_EQUAL_INT('Z', key("z"));
    TEST_ASSERT_EQUAL_INT('F', key("f")); /* the letter, not a function key */
    TEST_ASSERT_EQUAL_INT('0', key("0"));
    TEST_ASSERT_EQUAL_INT('9', key("9"));
}

void test_named_keys_are_case_insensitive(void) {
    TEST_ASSERT_EQUAL_INT(vk::kPageUp, key("PageUp"));
    TEST_ASSERT_EQUAL_INT(vk::kPageUp, key("pgup"));
    TEST_ASSERT_EQUAL_INT(vk::kPageDown, key("PAGEDOWN"));
    TEST_ASSERT_EQUAL_INT(vk::kPageDown, key("PgDn"));
    TEST_ASSERT_EQUAL_INT(vk::kUp, key("up"));
    TEST_ASSERT_EQUAL_INT(vk::kRight, key("Right"));
    TEST_ASSERT_EQUAL_INT(vk::kSpace, key("space"));
}

void test_numpad(void) {
    TEST_ASSERT_EQUAL_INT(vk::kNumpad0, key("NUMPAD0"));
    TEST_ASSERT_EQUAL_INT(vk::kNumpad0 + 7, key("numpad7"));
    assert_bad_key("NUMPAD");
    assert_bad_key("NUMPAD10");
}

void test_raw_hex_code(void) {
    TEST_ASSERT_EQUAL_INT(0x70, key("0x70"));
    TEST_ASSERT_EQUAL_INT(0xA5, key("0xa5"));
    assert_bad_key("0x");
    assert_bad_key("0x00");
    assert_bad_key("0xFF");
    assert_bad_key("0x1G");
}

void test_unknown_keys(void) {
    assert_bad_key("");
    assert_bad_key("ENTERR");
    assert_bad_key("AB");
    assert_bad_key("10");
    assert_bad_key(" F9");
}

/* ── KeyName (the inverse) ───────────────────────────────────────────────── */

static void assert_key_name(const char* expected, int vk_code) {
    const std::optional<std::string> name = KeyName(vk_code);
    TEST_ASSERT_TRUE_MESSAGE(name.has_value(), expected);
    TEST_ASSERT_EQUAL_STRING(expected, name->c_str());
}

void test_key_name_spellings(void) {
    assert_key_name("F9", vk::kF1 + 8);
    assert_key_name("F24", vk::kF24);
    assert_key_name("A", 'A');
    assert_key_name("7", '7');
    assert_key_name("NUMPAD7", vk::kNumpad0 + 7);
    assert_key_name("PAGEUP", vk::kPageUp); /* the canonical name, not the PGUP alias */
    assert_key_name("PAGEDOWN", vk::kPageDown);
    assert_key_name("SPACE", vk::kSpace);
    assert_key_name("0x0D", 0x0D); /* Enter has no name: two upper-case hex digits */
    assert_key_name("0xA5", 0xA5);
}

void test_key_name_out_of_range(void) {
    TEST_ASSERT_FALSE(KeyName(0).has_value());
    TEST_ASSERT_FALSE(KeyName(0xFF).has_value());
    TEST_ASSERT_FALSE(KeyName(0x100).has_value());
    TEST_ASSERT_FALSE(KeyName(-1).has_value());
}

/* What the GUI captures is saved by name and parsed back on the next start,
 * so every code must survive the trip. */
void test_every_key_name_parses_back(void) {
    for (int vk_code = 0x01; vk_code <= 0xFE; vk_code++) {
        const std::optional<std::string> name = KeyName(vk_code);
        TEST_ASSERT_TRUE(name.has_value());
        const std::optional<int> parsed = ParseKeyName(*name);
        TEST_ASSERT_TRUE_MESSAGE(parsed.has_value(), name->c_str());
        TEST_ASSERT_EQUAL_INT_MESSAGE(vk_code, *parsed, name->c_str());
    }
}

/* ── Button numbers ──────────────────────────────────────────────────────── */

void test_button_numbers(void) {
    TEST_ASSERT_EQUAL_INT(1, *ParseButtonNumber("1"));
    TEST_ASSERT_EQUAL_INT(kMaxJoystickButton, *ParseButtonNumber("32"));
    TEST_ASSERT_FALSE(ParseButtonNumber("0").has_value());
    TEST_ASSERT_FALSE(ParseButtonNumber("33").has_value());
    TEST_ASSERT_FALSE(ParseButtonNumber("-1").has_value());
    TEST_ASSERT_FALSE(ParseButtonNumber("5a").has_value());
    TEST_ASSERT_FALSE(ParseButtonNumber("").has_value());
}

/* ── Press detection ─────────────────────────────────────────────────────── */

/* Held for many ticks is still one screen change. */
void test_press_fires_once_per_press(void) {
    PressDetector detector;
    TEST_ASSERT_FALSE(detector.Update(false));
    TEST_ASSERT_TRUE(detector.Update(true));
    TEST_ASSERT_FALSE(detector.Update(true));
    TEST_ASSERT_FALSE(detector.Update(true));
    TEST_ASSERT_FALSE(detector.Update(false));
    TEST_ASSERT_TRUE(detector.Update(true));
}

/* A key already down at start-up (or a button held while the wheel is
 * plugged in) must not switch screens; only the next press does. */
void test_held_at_first_sample_does_not_fire(void) {
    PressDetector detector;
    TEST_ASSERT_FALSE(detector.Update(true));
    TEST_ASSERT_FALSE(detector.Update(true));
    TEST_ASSERT_FALSE(detector.Update(false));
    TEST_ASSERT_TRUE(detector.Update(true));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_function_keys);
    RUN_TEST(test_letters_and_digits_are_their_ascii_codes);
    RUN_TEST(test_named_keys_are_case_insensitive);
    RUN_TEST(test_numpad);
    RUN_TEST(test_raw_hex_code);
    RUN_TEST(test_unknown_keys);
    RUN_TEST(test_key_name_spellings);
    RUN_TEST(test_key_name_out_of_range);
    RUN_TEST(test_every_key_name_parses_back);
    RUN_TEST(test_button_numbers);
    RUN_TEST(test_press_fires_once_per_press);
    RUN_TEST(test_held_at_first_sample_does_not_fire);
    return UNITY_END();
}
