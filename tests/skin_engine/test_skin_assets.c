/**
 * @file test_skin_assets.c
 * @brief Unit tests for skin_font_magic_valid(), skin_image_magic_valid(),
 *        and skin_image_read_dims().
 */

#include "unity.h"
#include "skin_assets.h"
#include <string.h>
#include <stdint.h>

void setUp(void)    {}
void tearDown(void) {}

/* ── Helpers ────────────────────────────────────────────────────────────── */

/** Build a minimal valid font binary header (4 bytes: "LVGF"). */
static void make_font_header(uint8_t *buf) {
    buf[0] = 'L'; buf[1] = 'V'; buf[2] = 'G'; buf[3] = 'F';
}

/** Build a minimal valid image binary header (8 bytes). */
static void make_image_header(uint8_t *buf, uint16_t w, uint16_t h) {
    buf[0] = 'L'; buf[1] = 'V'; buf[2] = 'G'; buf[3] = 'I';
    buf[4] = (uint8_t)(w & 0xFF);
    buf[5] = (uint8_t)((w >> 8) & 0xFF);
    buf[6] = (uint8_t)(h & 0xFF);
    buf[7] = (uint8_t)((h >> 8) & 0xFF);
}

/* ── skin_font_magic_valid ──────────────────────────────────────────────── */

void test_font_magic_valid_correct(void) {
    uint8_t buf[8];
    make_font_header(buf);
    TEST_ASSERT_TRUE(skin_font_magic_valid(buf, sizeof(buf)));
}

void test_font_magic_valid_exactly_4_bytes(void) {
    uint8_t buf[4];
    make_font_header(buf);
    TEST_ASSERT_TRUE(skin_font_magic_valid(buf, 4));
}

void test_font_magic_null_buf(void) {
    TEST_ASSERT_FALSE(skin_font_magic_valid(NULL, 8));
}

void test_font_magic_zero_len(void) {
    uint8_t buf[4];
    make_font_header(buf);
    TEST_ASSERT_FALSE(skin_font_magic_valid(buf, 0));
}

void test_font_magic_len_too_small(void) {
    uint8_t buf[4];
    make_font_header(buf);
    TEST_ASSERT_FALSE(skin_font_magic_valid(buf, 3));
}

void test_font_magic_wrong_first_byte(void) {
    uint8_t buf[4] = {'X', 'V', 'G', 'F'};
    TEST_ASSERT_FALSE(skin_font_magic_valid(buf, 4));
}

void test_font_magic_wrong_last_byte(void) {
    uint8_t buf[4] = {'L', 'V', 'G', 'X'};
    TEST_ASSERT_FALSE(skin_font_magic_valid(buf, 4));
}

void test_font_magic_all_zeros(void) {
    uint8_t buf[4] = {0, 0, 0, 0};
    TEST_ASSERT_FALSE(skin_font_magic_valid(buf, 4));
}

void test_font_magic_image_magic_not_font(void) {
    /* "LVGI" should NOT pass the font check */
    uint8_t buf[8];
    make_image_header(buf, 100, 100);
    TEST_ASSERT_FALSE(skin_font_magic_valid(buf, sizeof(buf)));
}

/* ── skin_image_magic_valid ─────────────────────────────────────────────── */

void test_image_magic_valid_correct(void) {
    uint8_t buf[8];
    make_image_header(buf, 1024, 600);
    TEST_ASSERT_TRUE(skin_image_magic_valid(buf, sizeof(buf)));
}

void test_image_magic_null_buf(void) {
    TEST_ASSERT_FALSE(skin_image_magic_valid(NULL, 8));
}

void test_image_magic_len_too_small(void) {
    uint8_t buf[8];
    make_image_header(buf, 100, 100);
    /* Need at least SKIN_IMAGE_HEADER_SIZE bytes */
    TEST_ASSERT_FALSE(skin_image_magic_valid(buf, SKIN_IMAGE_HEADER_SIZE - 1));
}

void test_image_magic_wrong_byte(void) {
    uint8_t buf[8];
    make_image_header(buf, 100, 100);
    buf[2] = 'X'; /* corrupt third magic byte */
    TEST_ASSERT_FALSE(skin_image_magic_valid(buf, sizeof(buf)));
}

void test_image_magic_font_magic_not_image(void) {
    uint8_t buf[8];
    make_font_header(buf);
    TEST_ASSERT_FALSE(skin_image_magic_valid(buf, sizeof(buf)));
}

/* ── skin_image_read_dims ───────────────────────────────────────────────── */

void test_image_dims_1024x600(void) {
    uint8_t buf[8];
    make_image_header(buf, 1024, 600);
    uint16_t w, h;
    TEST_ASSERT_TRUE(skin_image_read_dims(buf, sizeof(buf), &w, &h));
    TEST_ASSERT_EQUAL_UINT16(1024, w);
    TEST_ASSERT_EQUAL_UINT16(600,  h);
}

void test_image_dims_320x240(void) {
    uint8_t buf[8];
    make_image_header(buf, 320, 240);
    uint16_t w, h;
    TEST_ASSERT_TRUE(skin_image_read_dims(buf, sizeof(buf), &w, &h));
    TEST_ASSERT_EQUAL_UINT16(320, w);
    TEST_ASSERT_EQUAL_UINT16(240, h);
}

void test_image_dims_max_values(void) {
    uint8_t buf[8];
    make_image_header(buf, 0xFFFF, 0xFFFF);
    uint16_t w, h;
    TEST_ASSERT_TRUE(skin_image_read_dims(buf, sizeof(buf), &w, &h));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, w);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, h);
}

void test_image_dims_zero_dimensions(void) {
    uint8_t buf[8];
    make_image_header(buf, 0, 0);
    uint16_t w, h;
    TEST_ASSERT_TRUE(skin_image_read_dims(buf, sizeof(buf), &w, &h));
    TEST_ASSERT_EQUAL_UINT16(0, w);
    TEST_ASSERT_EQUAL_UINT16(0, h);
}

void test_image_dims_null_buf(void) {
    uint16_t w, h;
    TEST_ASSERT_FALSE(skin_image_read_dims(NULL, 8, &w, &h));
}

void test_image_dims_null_w_out(void) {
    uint8_t buf[8];
    make_image_header(buf, 100, 100);
    uint16_t h;
    TEST_ASSERT_FALSE(skin_image_read_dims(buf, sizeof(buf), NULL, &h));
}

void test_image_dims_null_h_out(void) {
    uint8_t buf[8];
    make_image_header(buf, 100, 100);
    uint16_t w;
    TEST_ASSERT_FALSE(skin_image_read_dims(buf, sizeof(buf), &w, NULL));
}

void test_image_dims_bad_magic(void) {
    uint8_t buf[8] = {'X', 'X', 'X', 'X', 0, 0, 0, 0};
    uint16_t w, h;
    TEST_ASSERT_FALSE(skin_image_read_dims(buf, sizeof(buf), &w, &h));
}

void test_image_dims_buffer_too_small(void) {
    uint8_t buf[8];
    make_image_header(buf, 100, 100);
    uint16_t w, h;
    TEST_ASSERT_FALSE(skin_image_read_dims(buf, 7, &w, &h));
}

/* Confirm little-endian byte order: width = 0x0100 (256), stored as 00 01 */
void test_image_dims_little_endian_width(void) {
    uint8_t buf[8];
    make_image_header(buf, 256, 1);
    /* width bytes: buf[4]=0x00, buf[5]=0x01 */
    TEST_ASSERT_EQUAL_UINT8(0x00, buf[4]);
    TEST_ASSERT_EQUAL_UINT8(0x01, buf[5]);
    uint16_t w, h;
    TEST_ASSERT_TRUE(skin_image_read_dims(buf, sizeof(buf), &w, &h));
    TEST_ASSERT_EQUAL_UINT16(256, w);
}

/* ── Main ───────────────────────────────────────────────────────────────── */

int main(void) {
    UNITY_BEGIN();

    /* font magic */
    RUN_TEST(test_font_magic_valid_correct);
    RUN_TEST(test_font_magic_valid_exactly_4_bytes);
    RUN_TEST(test_font_magic_null_buf);
    RUN_TEST(test_font_magic_zero_len);
    RUN_TEST(test_font_magic_len_too_small);
    RUN_TEST(test_font_magic_wrong_first_byte);
    RUN_TEST(test_font_magic_wrong_last_byte);
    RUN_TEST(test_font_magic_all_zeros);
    RUN_TEST(test_font_magic_image_magic_not_font);

    /* image magic */
    RUN_TEST(test_image_magic_valid_correct);
    RUN_TEST(test_image_magic_null_buf);
    RUN_TEST(test_image_magic_len_too_small);
    RUN_TEST(test_image_magic_wrong_byte);
    RUN_TEST(test_image_magic_font_magic_not_image);

    /* image dimensions */
    RUN_TEST(test_image_dims_1024x600);
    RUN_TEST(test_image_dims_320x240);
    RUN_TEST(test_image_dims_max_values);
    RUN_TEST(test_image_dims_zero_dimensions);
    RUN_TEST(test_image_dims_null_buf);
    RUN_TEST(test_image_dims_null_w_out);
    RUN_TEST(test_image_dims_null_h_out);
    RUN_TEST(test_image_dims_bad_magic);
    RUN_TEST(test_image_dims_buffer_too_small);
    RUN_TEST(test_image_dims_little_endian_width);

    return UNITY_END();
}
