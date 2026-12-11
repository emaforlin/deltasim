/**
 * @file test_preflight_report.c
 * @brief The preflight image's verdict and result line (#166): the two example
 *        lines byte for byte, each check failing alone, the order of `fail`.
 */

#include "preflight_report.h"
#include "unity.h"
#include <stdint.h>
#include <string.h>

#define MB (1024u * 1024u)

void setUp(void) {}
void tearDown(void) {}

static preflight_facts_t good(void) {
	preflight_facts_t f = {.flash_bytes = 16 * MB,
						   .psram_bytes = 8 * MB,
						   .expander = PREFLIGHT_EXPANDER_OK,
						   .touch = true,
						   .panel_w = 1024,
						   .panel_h = 600,
						   .code = 4821};
	return f;
}

static void line_of(const preflight_facts_t *f, char *buf, size_t size) {
	TEST_ASSERT_TRUE(preflight_format_line(f, buf, size) > 0);
}

static void test_pass_line(void) {
	preflight_facts_t f = good();
	char line[PREFLIGHT_LINE_MAX];
	int n = preflight_format_line(&f, line, sizeof line);
	const char *expected = "PREFLIGHT v=1 result=PASS fail=none flash=16 psram=8 touch=GT911 expander=OK panel=1024x600 code=4821";
	TEST_ASSERT_EQUAL_UINT32(0, preflight_failures(&f));
	TEST_ASSERT_EQUAL_INT((int)strlen(expected), n);
	TEST_ASSERT_EQUAL_STRING(expected, line);
}

static void test_fail_line(void) {
	preflight_facts_t f = {.flash_bytes = 8 * MB};
	char line[PREFLIGHT_LINE_MAX];
	preflight_format_line(&f, line, sizeof line);
	TEST_ASSERT_EQUAL_STRING("PREFLIGHT v=1 result=FAIL fail=flash,psram,expander,touch flash=8 psram=0 touch=- expander=- panel=- code=-",
							 line);
}

static void test_each_check_fails_alone(void) {
	char line[PREFLIGHT_LINE_MAX];
	preflight_facts_t f;

	f = good();
	f.flash_bytes = 8 * MB;
	TEST_ASSERT_EQUAL_UINT32(PREFLIGHT_FAIL_FLASH, preflight_failures(&f));
	line_of(&f, line, sizeof line);
	TEST_ASSERT_NOT_NULL(strstr(line, "fail=flash flash=8 "));

	f = good();
	f.psram_bytes = 0;
	TEST_ASSERT_EQUAL_UINT32(PREFLIGHT_FAIL_PSRAM, preflight_failures(&f));
	line_of(&f, line, sizeof line);
	TEST_ASSERT_NOT_NULL(strstr(line, "fail=psram "));

	f = good();
	f.expander = PREFLIGHT_EXPANDER_NONE;
	TEST_ASSERT_EQUAL_UINT32(PREFLIGHT_FAIL_EXPANDER, preflight_failures(&f));
	line_of(&f, line, sizeof line);
	TEST_ASSERT_NOT_NULL(strstr(line, "fail=expander "));
	TEST_ASSERT_NOT_NULL(strstr(line, "expander=- "));

	f = good();
	f.touch = false;
	TEST_ASSERT_EQUAL_UINT32(PREFLIGHT_FAIL_TOUCH, preflight_failures(&f));
	line_of(&f, line, sizeof line);
	TEST_ASSERT_NOT_NULL(strstr(line, "fail=touch "));

	f = good();
	f.panel_w = 800;
	f.panel_h = 480;
	TEST_ASSERT_EQUAL_UINT32(PREFLIGHT_FAIL_PANEL, preflight_failures(&f));
	line_of(&f, line, sizeof line);
	TEST_ASSERT_NOT_NULL(strstr(line, "fail=panel "));
	TEST_ASSERT_NOT_NULL(strstr(line, "panel=800x480 code=-"));
}

static void test_fail_order(void) {
	preflight_facts_t f = good();
	char line[PREFLIGHT_LINE_MAX];
	f.flash_bytes = 0;
	f.expander = PREFLIGHT_EXPANDER_OTHER;
	f.panel_w = 800;
	f.panel_h = 480;
	line_of(&f, line, sizeof line);
	TEST_ASSERT_NOT_NULL(strstr(line, "fail=flash,expander,panel "));
}

static void test_thresholds(void) {
	preflight_facts_t f = good();
	f.flash_bytes = 16 * MB - 1;
	TEST_ASSERT_EQUAL_UINT32(PREFLIGHT_FAIL_FLASH, preflight_failures(&f));
	f.flash_bytes = 32 * MB;
	TEST_ASSERT_EQUAL_UINT32(0, preflight_failures(&f));

	f = good();
	f.psram_bytes = 8 * MB - 1;
	TEST_ASSERT_EQUAL_UINT32(PREFLIGHT_FAIL_PSRAM, preflight_failures(&f));
	f.psram_bytes = 32 * MB;
	TEST_ASSERT_EQUAL_UINT32(0, preflight_failures(&f));
}

static void test_other_expander_fails_and_is_named(void) {
	preflight_facts_t f = good();
	char line[PREFLIGHT_LINE_MAX];
	f.expander = PREFLIGHT_EXPANDER_OTHER;
	TEST_ASSERT_EQUAL_UINT32(PREFLIGHT_FAIL_EXPANDER, preflight_failures(&f));
	line_of(&f, line, sizeof line);
	TEST_ASSERT_NOT_NULL(strstr(line, "expander=OTHER "));
}

static void test_no_touch_hides_the_panel_and_does_not_fail_it(void) {
	preflight_facts_t f = good();
	char line[PREFLIGHT_LINE_MAX];
	f.touch = false;
	f.panel_w = 800; /* ignored */
	f.panel_h = 480;
	TEST_ASSERT_EQUAL_UINT32(PREFLIGHT_FAIL_TOUCH, preflight_failures(&f));
	line_of(&f, line, sizeof line);
	TEST_ASSERT_NOT_NULL(strstr(line, "touch=- "));
	TEST_ASSERT_NOT_NULL(strstr(line, "panel=- "));
	TEST_ASSERT_NULL(strstr(line, "panel,"));
	TEST_ASSERT_NULL(strstr(line, "fail=touch,panel"));
}

static void test_code_is_dash_on_every_failure(void) {
	char line[PREFLIGHT_LINE_MAX];
	preflight_facts_t f = good();
	f.psram_bytes = 0;
	line_of(&f, line, sizeof line);
	TEST_ASSERT_NOT_NULL(strstr(line, " code=-"));
	TEST_ASSERT_NULL(strstr(line, "4821"));
}

static void test_code_is_four_digits(void) {
	char line[PREFLIGHT_LINE_MAX];
	preflight_facts_t f = good();
	f.code = 1000;
	line_of(&f, line, sizeof line);
	TEST_ASSERT_NOT_NULL(strstr(line, " code=1000"));
	f.code = 9999;
	line_of(&f, line, sizeof line);
	TEST_ASSERT_NOT_NULL(strstr(line, " code=9999"));
}

static void test_short_buffer_is_not_overrun(void) {
	preflight_facts_t f = good();
	char line[PREFLIGHT_LINE_MAX];
	const size_t full = strlen("PREFLIGHT v=1 result=PASS fail=none flash=16 psram=8 touch=GT911 expander=OK panel=1024x600 code=4821");
	char guarded[PREFLIGHT_LINE_MAX + 2];

	TEST_ASSERT_EQUAL_INT(-1, preflight_format_line(&f, line, 20));
	TEST_ASSERT_EQUAL_INT(-1, preflight_format_line(&f, line, full)); /* no room for the terminator */
	TEST_ASSERT_EQUAL_INT((int)full, preflight_format_line(&f, line, full + 1));

	memset(guarded, 0x5A, sizeof guarded);
	TEST_ASSERT_EQUAL_INT(-1, preflight_format_line(&f, guarded + 1, 20));
	TEST_ASSERT_EQUAL_UINT8(0x5A, (uint8_t)guarded[0]);
	for (size_t i = 21; i < sizeof guarded; i++) {
		TEST_ASSERT_EQUAL_UINT8(0x5A, (uint8_t)guarded[i]);
	}
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_pass_line);
	RUN_TEST(test_fail_line);
	RUN_TEST(test_each_check_fails_alone);
	RUN_TEST(test_fail_order);
	RUN_TEST(test_thresholds);
	RUN_TEST(test_other_expander_fails_and_is_named);
	RUN_TEST(test_no_touch_hides_the_panel_and_does_not_fail_it);
	RUN_TEST(test_code_is_dash_on_every_failure);
	RUN_TEST(test_code_is_four_digits);
	RUN_TEST(test_short_buffer_is_not_overrun);
	return UNITY_END();
}
