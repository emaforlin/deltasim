/**
 * Host tests for the binding capture's platform-free half
 * (app/input/capture_detector.h): which press a "press the key / button you want"
 * prompt takes.
 */

#include <unity.h>

#include <bitset>
#include <initializer_list>

#include "app/input/capture_detector.h"

void setUp(void) {}
void tearDown(void) {}

static std::bitset<256> keys(std::initializer_list<int> down) {
    std::bitset<256> bits;
    for (int vk_code : down) bits.set(static_cast<size_t>(vk_code));
    return bits;
}

/* ── Keys ────────────────────────────────────────────────────────────────── */

void test_key_press_is_captured(void) {
    KeyCaptureDetector detector;
    TEST_ASSERT_FALSE(detector.Feed(keys({})).has_value());
    TEST_ASSERT_FALSE(detector.Feed(keys({})).has_value());
    const std::optional<int> captured = detector.Feed(keys({vk::kF1 + 8}));
    TEST_ASSERT_TRUE(captured.has_value());
    TEST_ASSERT_EQUAL_INT(vk::kF1 + 8, *captured);
}

/* The Enter that confirmed a dialog, or anything else held when the capture
 * starts, must not be taken; only a key pressed after that is. */
void test_key_held_at_start_is_not_captured(void) {
    KeyCaptureDetector detector;
    TEST_ASSERT_FALSE(detector.Feed(keys({0x0D})).has_value());
    TEST_ASSERT_FALSE(detector.Feed(keys({0x0D})).has_value());
    TEST_ASSERT_EQUAL_INT('A', *detector.Feed(keys({0x0D, 'A'})));
}

void test_key_released_and_pressed_again_is_captured(void) {
    KeyCaptureDetector detector;
    detector.Feed(keys({'Q'}));
    TEST_ASSERT_FALSE(detector.Feed(keys({})).has_value());
    TEST_ASSERT_EQUAL_INT('Q', *detector.Feed(keys({'Q'})));
}

void test_lowest_new_key_wins(void) {
    KeyCaptureDetector detector;
    detector.Feed(keys({}));
    TEST_ASSERT_EQUAL_INT('B', *detector.Feed(keys({'Z', 'B'})));
}

/* The click on "Change…" is a mouse button; Ctrl+... is on its way to a
 * shortcut. Neither is a binding, but the key pressed with them is. */
void test_mouse_and_modifiers_are_ignored(void) {
    KeyCaptureDetector detector;
    detector.Feed(keys({}));
    TEST_ASSERT_FALSE(detector.Feed(keys({0x01, 0x02, 0x04, vk::kXButton2})).has_value());
    TEST_ASSERT_FALSE(detector.Feed(keys({vk::kShift, vk::kShift + 1, vk::kMenu})).has_value());
    TEST_ASSERT_FALSE(detector.Feed(keys({vk::kLShift, vk::kLShift + 2, vk::kRMenu})).has_value());
    TEST_ASSERT_FALSE(detector.Feed(keys({vk::kLWin, vk::kRWin})).has_value());
    TEST_ASSERT_EQUAL_INT(vk::kSpace, *detector.Feed(keys({vk::kLShift, vk::kSpace})));
}

void test_escape_cancels(void) {
    KeyCaptureDetector detector;
    detector.Feed(keys({}));
    TEST_ASSERT_EQUAL_INT(kCaptureCancelled, *detector.Feed(keys({vk::kEscape})));
}

void test_codes_outside_the_bindable_range_are_never_captured(void) {
    KeyCaptureDetector detector;
    detector.Feed(keys({}));
    TEST_ASSERT_FALSE(detector.Feed(keys({0x00, 0xFF})).has_value());
}

/* ── Buttons ─────────────────────────────────────────────────────────────── */

void test_button_press_is_captured_one_based(void) {
    ButtonCaptureDetector detector;
    TEST_ASSERT_FALSE(detector.Feed(0).has_value());
    TEST_ASSERT_EQUAL_INT(1, *detector.Feed(1u << 0));

    ButtonCaptureDetector last;
    last.Feed(0);
    TEST_ASSERT_EQUAL_INT(32, *last.Feed(1u << 31));
}

void test_button_held_at_start_is_not_captured(void) {
    ButtonCaptureDetector detector;
    TEST_ASSERT_FALSE(detector.Feed(1u << 4).has_value()); /* button 5 resting down */
    TEST_ASSERT_FALSE(detector.Feed(1u << 4).has_value());
    TEST_ASSERT_EQUAL_INT(2, *detector.Feed((1u << 4) | (1u << 1)));
}

void test_lowest_new_button_wins(void) {
    ButtonCaptureDetector detector;
    detector.Feed(0);
    TEST_ASSERT_EQUAL_INT(3, *detector.Feed((1u << 9) | (1u << 2)));
}

void test_button_release_is_not_a_press(void) {
    ButtonCaptureDetector detector;
    detector.Feed(0);
    detector.Feed(1u << 0);
    TEST_ASSERT_FALSE(detector.Feed(0).has_value());
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_key_press_is_captured);
    RUN_TEST(test_key_held_at_start_is_not_captured);
    RUN_TEST(test_key_released_and_pressed_again_is_captured);
    RUN_TEST(test_lowest_new_key_wins);
    RUN_TEST(test_mouse_and_modifiers_are_ignored);
    RUN_TEST(test_escape_cancels);
    RUN_TEST(test_codes_outside_the_bindable_range_are_never_captured);
    RUN_TEST(test_button_press_is_captured_one_based);
    RUN_TEST(test_button_held_at_start_is_not_captured);
    RUN_TEST(test_lowest_new_button_wins);
    RUN_TEST(test_button_release_is_not_a_press);
    return UNITY_END();
}
