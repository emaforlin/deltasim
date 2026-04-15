/**
 * @file test_skin_color.c
 * @brief Unit tests for skin_color_parse().
 *
 * Covers: valid inputs, edge colours, case-insensitive hex, and all error
 * paths (NULL args, bad prefix, wrong length, non-hex characters).
 */

#include "unity.h"
#include "skin_color.h"
#include <string.h>

/* ── setUp / tearDown (required by Unity) ─────────────────────────────── */

void setUp(void)    {}
void tearDown(void) {}

/* ── Helpers ────────────────────────────────────────────────────────────── */

static skin_color_t parse_ok(const char *hex) {
    skin_color_t c = {0};
    int rc = (int)skin_color_parse(hex, &c);
    TEST_ASSERT_TRUE_MESSAGE(rc, hex);
    return c;
}

/* ── Tests: valid inputs ────────────────────────────────────────────────── */

void test_color_all_zeros(void) {
    skin_color_t c = parse_ok("#00000000");
    TEST_ASSERT_EQUAL_UINT8(0x00, c.a);
    TEST_ASSERT_EQUAL_UINT8(0x00, c.r);
    TEST_ASSERT_EQUAL_UINT8(0x00, c.g);
    TEST_ASSERT_EQUAL_UINT8(0x00, c.b);
}

void test_color_all_ff(void) {
    skin_color_t c = parse_ok("#FFFFFFFF");
    TEST_ASSERT_EQUAL_UINT8(0xFF, c.a);
    TEST_ASSERT_EQUAL_UINT8(0xFF, c.r);
    TEST_ASSERT_EQUAL_UINT8(0xFF, c.g);
    TEST_ASSERT_EQUAL_UINT8(0xFF, c.b);
}

void test_color_opaque_red(void) {
    skin_color_t c = parse_ok("#FFFF0000");
    TEST_ASSERT_EQUAL_UINT8(0xFF, c.a);
    TEST_ASSERT_EQUAL_UINT8(0xFF, c.r);
    TEST_ASSERT_EQUAL_UINT8(0x00, c.g);
    TEST_ASSERT_EQUAL_UINT8(0x00, c.b);
}

void test_color_opaque_green(void) {
    skin_color_t c = parse_ok("#FF00FF00");
    TEST_ASSERT_EQUAL_UINT8(0xFF, c.a);
    TEST_ASSERT_EQUAL_UINT8(0x00, c.r);
    TEST_ASSERT_EQUAL_UINT8(0xFF, c.g);
    TEST_ASSERT_EQUAL_UINT8(0x00, c.b);
}

void test_color_opaque_blue(void) {
    skin_color_t c = parse_ok("#FF0000FF");
    TEST_ASSERT_EQUAL_UINT8(0xFF, c.a);
    TEST_ASSERT_EQUAL_UINT8(0x00, c.r);
    TEST_ASSERT_EQUAL_UINT8(0x00, c.g);
    TEST_ASSERT_EQUAL_UINT8(0xFF, c.b);
}

void test_color_semi_transparent(void) {
    skin_color_t c = parse_ok("#80FFFFFF");
    TEST_ASSERT_EQUAL_UINT8(0x80, c.a);
    TEST_ASSERT_EQUAL_UINT8(0xFF, c.r);
    TEST_ASSERT_EQUAL_UINT8(0xFF, c.g);
    TEST_ASSERT_EQUAL_UINT8(0xFF, c.b);
}

void test_color_arbitrary_value(void) {
    /* #AARRGGBB = #1A2B3C4D */
    skin_color_t c = parse_ok("#1A2B3C4D");
    TEST_ASSERT_EQUAL_UINT8(0x1A, c.a);
    TEST_ASSERT_EQUAL_UINT8(0x2B, c.r);
    TEST_ASSERT_EQUAL_UINT8(0x3C, c.g);
    TEST_ASSERT_EQUAL_UINT8(0x4D, c.b);
}

void test_color_lowercase_hex(void) {
    skin_color_t c = parse_ok("#ffae0000");
    TEST_ASSERT_EQUAL_UINT8(0xFF, c.a);
    TEST_ASSERT_EQUAL_UINT8(0xAE, c.r);
    TEST_ASSERT_EQUAL_UINT8(0x00, c.g);
    TEST_ASSERT_EQUAL_UINT8(0x00, c.b);
}

void test_color_mixed_case_hex(void) {
    skin_color_t c = parse_ok("#FfAe0000");
    TEST_ASSERT_EQUAL_UINT8(0xFF, c.a);
    TEST_ASSERT_EQUAL_UINT8(0xAE, c.r);
    TEST_ASSERT_EQUAL_UINT8(0x00, c.g);
    TEST_ASSERT_EQUAL_UINT8(0x00, c.b);
}

void test_color_does_not_modify_out_on_success(void) {
    skin_color_t c;
    memset(&c, 0xAB, sizeof(c)); /* poison */
    bool ok = skin_color_parse("#FF112233", &c);
    TEST_ASSERT_TRUE(ok);
    TEST_ASSERT_EQUAL_UINT8(0xFF, c.a);
    TEST_ASSERT_EQUAL_UINT8(0x11, c.r);
    TEST_ASSERT_EQUAL_UINT8(0x22, c.g);
    TEST_ASSERT_EQUAL_UINT8(0x33, c.b);
}

/* ── Tests: error paths ─────────────────────────────────────────────────── */

void test_color_null_hex(void) {
    skin_color_t c = {0};
    TEST_ASSERT_FALSE(skin_color_parse(NULL, &c));
}

void test_color_null_out(void) {
    TEST_ASSERT_FALSE(skin_color_parse("#FFFFFFFF", NULL));
}

void test_color_both_null(void) {
    TEST_ASSERT_FALSE(skin_color_parse(NULL, NULL));
}

void test_color_missing_hash(void) {
    skin_color_t c = {0};
    TEST_ASSERT_FALSE(skin_color_parse("FFFFFFFF", &c));
}

void test_color_too_short(void) {
    skin_color_t c = {0};
    TEST_ASSERT_FALSE(skin_color_parse("#FFFF", &c));
}

void test_color_too_long(void) {
    skin_color_t c = {0};
    TEST_ASSERT_FALSE(skin_color_parse("#FFFFFFFFFF", &c));
}

void test_color_empty_string(void) {
    skin_color_t c = {0};
    TEST_ASSERT_FALSE(skin_color_parse("", &c));
}

void test_color_hash_only(void) {
    skin_color_t c = {0};
    TEST_ASSERT_FALSE(skin_color_parse("#", &c));
}

void test_color_invalid_char_g(void) {
    skin_color_t c = {0};
    TEST_ASSERT_FALSE(skin_color_parse("#GG000000", &c));
}

void test_color_invalid_char_space(void) {
    skin_color_t c = {0};
    TEST_ASSERT_FALSE(skin_color_parse("#FF 00000", &c));
}

/* ── Main ───────────────────────────────────────────────────────────────── */

int main(void) {
    UNITY_BEGIN();

    /* Valid inputs */
    RUN_TEST(test_color_all_zeros);
    RUN_TEST(test_color_all_ff);
    RUN_TEST(test_color_opaque_red);
    RUN_TEST(test_color_opaque_green);
    RUN_TEST(test_color_opaque_blue);
    RUN_TEST(test_color_semi_transparent);
    RUN_TEST(test_color_arbitrary_value);
    RUN_TEST(test_color_lowercase_hex);
    RUN_TEST(test_color_mixed_case_hex);
    RUN_TEST(test_color_does_not_modify_out_on_success);

    /* Error paths */
    RUN_TEST(test_color_null_hex);
    RUN_TEST(test_color_null_out);
    RUN_TEST(test_color_both_null);
    RUN_TEST(test_color_missing_hash);
    RUN_TEST(test_color_too_short);
    RUN_TEST(test_color_too_long);
    RUN_TEST(test_color_empty_string);
    RUN_TEST(test_color_hash_only);
    RUN_TEST(test_color_invalid_char_g);
    RUN_TEST(test_color_invalid_char_space);

    return UNITY_END();
}
