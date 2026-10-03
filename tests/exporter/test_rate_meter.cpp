/**
 * Host tests for the GUI's frames-per-second meter (gui/rate_meter.h).
 */

#include <unity.h>

#include "gui/rate_meter.h"

void setUp(void) {}
void tearDown(void) {}

void test_no_rate_before_two_samples(void) {
    RateMeter meter;
    TEST_ASSERT_EQUAL_FLOAT(0.0f, static_cast<float>(meter.Rate()));
    meter.Sample(1.0, 100);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, static_cast<float>(meter.Rate()));
    meter.Sample(1.0, 120);  // no time has passed
    TEST_ASSERT_EQUAL_FLOAT(0.0f, static_cast<float>(meter.Rate()));
}

/* The GUI samples at its own frame rate (here 10 fps, unfocused); the sim
 * publishes at 60. */
void test_steady_rate(void) {
    RateMeter meter;
    for (int i = 0; i <= 50; i++) meter.Sample(i * 0.1, static_cast<uint64_t>(i * 6));
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 60.0f, static_cast<float>(meter.Rate()));
}

/* Only the last second counts: a stall shows up within it. */
void test_window_forgets_old_samples(void) {
    RateMeter meter;
    for (int i = 0; i <= 20; i++) meter.Sample(i * 0.1, static_cast<uint64_t>(i * 6));  // 60/s for 2 s
    for (int i = 21; i <= 40; i++) meter.Sample(i * 0.1, 120);                          // then nothing
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, static_cast<float>(meter.Rate()));
}

/* A new session starts its count from 0 again. */
void test_counter_drop_starts_over(void) {
    RateMeter meter;
    meter.Sample(0.0, 1000);
    meter.Sample(0.5, 1030);
    meter.Sample(0.6, 0);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, static_cast<float>(meter.Rate()));
    meter.Sample(1.6, 60);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 60.0f, static_cast<float>(meter.Rate()));
}

void test_reset(void) {
    RateMeter meter;
    meter.Sample(0.0, 0);
    meter.Sample(1.0, 60);
    meter.Reset();
    TEST_ASSERT_EQUAL_FLOAT(0.0f, static_cast<float>(meter.Rate()));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_no_rate_before_two_samples);
    RUN_TEST(test_steady_rate);
    RUN_TEST(test_window_forgets_old_samples);
    RUN_TEST(test_counter_drop_starts_over);
    RUN_TEST(test_reset);
    return UNITY_END();
}
