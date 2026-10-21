/**
 * @file test_skin_assets.c
 * @brief Unit tests for skin_font_magic_valid(), skin_image_magic_valid(),
 *        and skin_image_read_dims().
 */

#include "skin_assets.h"
#include "unity.h"
#include <stdint.h>
#include <string.h>

void setUp(void) {}
void tearDown(void) {}

/* ── Helpers ────────────────────────────────────────────────────────────── */

/** Build a minimal valid font binary header (8 bytes: 4-byte length + "head"). */
static void make_font_header(uint8_t *buf) {
  buf[0] = 0; buf[1] = 0; buf[2] = 0; buf[3] = 0;
  buf[4] = 'h';
  buf[5] = 'e';
  buf[6] = 'a';
  buf[7] = 'd';
}

/** Build a minimal valid LVGL 9 image binary header (12 bytes). */
static void make_image_header(uint8_t *buf, uint16_t w, uint16_t h) {
  buf[0] = 0x19;
  buf[1] = 0;
  buf[2] = 0;
  buf[3] = 0;
  buf[4] = (uint8_t)(w & 0xFF);
  buf[5] = (uint8_t)((w >> 8) & 0xFF);
  buf[6] = (uint8_t)(h & 0xFF);
  buf[7] = (uint8_t)((h >> 8) & 0xFF);
  buf[8] = 0;
  buf[9] = 0;
  buf[10] = 0;
  buf[11] = 0;
}

/** Build n skin_asset_t elements with the given type and magic_generator */
// static void create_assets_pool(skin_asset_t *assets, size_t n, skin_type_t
// type,
//                                void (*magic_generator)(uint8_t *buf)) {
//   for (size_t i = 0; i < n; i++) {
//     magic_generator(assets[i].data);
//     assets[i].type = type;
//   }
// }

/* ── skin_font_magic_valid ──────────────────────────────────────────────── */
void test_font_magic_valid_correct(void) {
  uint8_t buf[12];
  make_font_header(buf);
  TEST_ASSERT_TRUE(skin_font_magic_valid(buf, sizeof(buf)));
}

void test_font_magic_exact_8_bytes(void) {
  uint8_t buf[8];
  make_font_header(buf);
  TEST_ASSERT_TRUE(skin_font_magic_valid(buf, SKIN_FONT_HEADER_SIZE));
}

void test_font_magic_null_buf(void) {
  TEST_ASSERT_FALSE(skin_font_magic_valid(NULL, 8));
}

void test_font_magic_zero_len(void) {
  uint8_t buf[8];
  make_font_header(buf);
  TEST_ASSERT_FALSE(skin_font_magic_valid(buf, 0));
}

void test_font_magic_len_too_small(void) {
  uint8_t buf[8];
  make_font_header(buf);
  TEST_ASSERT_FALSE(skin_font_magic_valid(buf, SKIN_FONT_HEADER_SIZE - 1));
}

void test_font_magic_wrong_first_byte(void) {
  uint8_t buf[8];
  make_font_header(buf);
  buf[4] = 'X';
  TEST_ASSERT_FALSE(skin_font_magic_valid(buf, 8));
}

void test_font_magic_wrong_last_byte(void) {
  uint8_t buf[8];
  make_font_header(buf);
  buf[7] = 'X';
  TEST_ASSERT_FALSE(skin_font_magic_valid(buf, 8));
}

void test_font_magic_image_magic_not_found(void) {
  uint8_t buf[12];
  make_image_header(buf, 100, 100);
  TEST_ASSERT_FALSE(skin_font_magic_valid(buf, sizeof(buf)));
}

/* ── skin_image_magic_valid ─────────────────────────────────────────────── */

void test_image_magic_valid_correct(void) {
  uint8_t buf[12];
  make_image_header(buf, 1024, 600);
  TEST_ASSERT_TRUE(skin_image_magic_valid(buf, sizeof(buf)));
}

void test_image_magic_null_buf(void) {
  TEST_ASSERT_FALSE(skin_image_magic_valid(NULL, 12));
}

void test_image_magic_len_too_small(void) {
  uint8_t buf[12];
  make_image_header(buf, 100, 100);
  TEST_ASSERT_FALSE(skin_image_magic_valid(buf, SKIN_IMAGE_HEADER_SIZE - 1));
}

void test_image_magic_wrong_byte(void) {
  uint8_t buf[12];
  make_image_header(buf, 100, 100);
  buf[0] = 0x00; /* corrupt magic byte */
  TEST_ASSERT_FALSE(skin_image_magic_valid(buf, sizeof(buf)));
}

void test_image_magic_font_magic_not_image(void) {
  uint8_t buf[12];
  memset(buf, 0, sizeof(buf));
  make_font_header(buf);
  TEST_ASSERT_FALSE(skin_image_magic_valid(buf, sizeof(buf)));
}

/* ── skin_image_read_dims ───────────────────────────────────────────────── */

void test_image_dims_1024x600(void) {
  uint8_t buf[12];
  make_image_header(buf, 1024, 600);
  uint16_t w, h;
  TEST_ASSERT_TRUE(skin_image_read_dims(buf, sizeof(buf), &w, &h));
  TEST_ASSERT_EQUAL_UINT16(1024, w);
  TEST_ASSERT_EQUAL_UINT16(600, h);
}

void test_image_dims_320x240(void) {
  uint8_t buf[12];
  make_image_header(buf, 320, 240);
  uint16_t w, h;
  TEST_ASSERT_TRUE(skin_image_read_dims(buf, sizeof(buf), &w, &h));
  TEST_ASSERT_EQUAL_UINT16(320, w);
  TEST_ASSERT_EQUAL_UINT16(240, h);
}

void test_image_dims_max_values(void) {
  uint8_t buf[12];
  make_image_header(buf, 0xFFFF, 0xFFFF);
  uint16_t w, h;
  TEST_ASSERT_TRUE(skin_image_read_dims(buf, sizeof(buf), &w, &h));
  TEST_ASSERT_EQUAL_UINT16(0xFFFF, w);
  TEST_ASSERT_EQUAL_UINT16(0xFFFF, h);
}

void test_image_dims_zero_dimensions(void) {
  uint8_t buf[12];
  make_image_header(buf, 0, 0);
  uint16_t w, h;
  TEST_ASSERT_TRUE(skin_image_read_dims(buf, sizeof(buf), &w, &h));
  TEST_ASSERT_EQUAL_UINT16(0, w);
  TEST_ASSERT_EQUAL_UINT16(0, h);
}

void test_image_dims_null_buf(void) {
  uint16_t w, h;
  TEST_ASSERT_FALSE(skin_image_read_dims(NULL, 12, &w, &h));
}

void test_image_dims_null_w_out(void) {
  uint8_t buf[12];
  make_image_header(buf, 100, 100);
  uint16_t h;
  TEST_ASSERT_FALSE(skin_image_read_dims(buf, sizeof(buf), NULL, &h));
}

void test_image_dims_null_h_out(void) {
  uint8_t buf[12];
  make_image_header(buf, 100, 100);
  uint16_t w;
  TEST_ASSERT_FALSE(skin_image_read_dims(buf, sizeof(buf), &w, NULL));
}

void test_image_dims_bad_magic(void) {
  uint8_t buf[12] = {0};
  buf[0] = 'X';
  uint16_t w, h;
  TEST_ASSERT_FALSE(skin_image_read_dims(buf, sizeof(buf), &w, &h));
}

void test_image_dims_buffer_too_small(void) {
  uint8_t buf[12];
  make_image_header(buf, 100, 100);
  uint16_t w, h;
  TEST_ASSERT_FALSE(skin_image_read_dims(buf, SKIN_IMAGE_HEADER_SIZE - 1, &w, &h));
}

void test_image_dims_little_endian_width(void) {
  uint8_t buf[12];
  make_image_header(buf, 256, 1);
  TEST_ASSERT_EQUAL_UINT8(0x00, buf[4]);
  TEST_ASSERT_EQUAL_UINT8(0x01, buf[5]);
  uint16_t w, h;
  TEST_ASSERT_TRUE(skin_image_read_dims(buf, sizeof(buf), &w, &h));
  TEST_ASSERT_EQUAL_UINT16(256, w);
}

/* ── skin_asset_find ────────────────────────────────────────────────────── */

void test_asset_find_null_assets(void) {
  TEST_ASSERT_EQUAL_INT(-1, skin_asset_find(NULL, 0, "fonts/a.bin"));
}

void test_asset_find_null_path(void) {
  skin_asset_t assets[1];
  strncpy(assets[0].path, "fonts/a.bin", SKIN_ASSET_PATH_LEN);
  assets[0].type = SKIN_ASSET_FONT;
  TEST_ASSERT_EQUAL_INT(-1, skin_asset_find(assets, 1, NULL));
}

void test_asset_find_zero_count(void) {
  skin_asset_t assets[1];
  strncpy(assets[0].path, "fonts/a.bin", SKIN_ASSET_PATH_LEN);
  assets[0].type = SKIN_ASSET_FONT;
  TEST_ASSERT_EQUAL_INT(-1, skin_asset_find(assets, 0, "fonts/a.bin"));
}

void test_asset_find_match_first(void) {
  skin_asset_t assets[3];
  strncpy(assets[0].path, "fonts/a.bin", SKIN_ASSET_PATH_LEN);
  assets[0].type = SKIN_ASSET_FONT;
  strncpy(assets[1].path, "fonts/b.bin", SKIN_ASSET_PATH_LEN);
  assets[1].type = SKIN_ASSET_FONT;
  strncpy(assets[2].path, "images/bg.bin", SKIN_ASSET_PATH_LEN);
  assets[2].type = SKIN_ASSET_IMAGE;
  TEST_ASSERT_EQUAL_INT(0, skin_asset_find(assets, 3, "fonts/a.bin"));
}

void test_asset_find_match_middle(void) {
  skin_asset_t assets[3];
  strncpy(assets[0].path, "fonts/a.bin", SKIN_ASSET_PATH_LEN);
  assets[0].type = SKIN_ASSET_FONT;
  strncpy(assets[1].path, "fonts/b.bin", SKIN_ASSET_PATH_LEN);
  assets[1].type = SKIN_ASSET_FONT;
  strncpy(assets[2].path, "images/bg.bin", SKIN_ASSET_PATH_LEN);
  assets[2].type = SKIN_ASSET_IMAGE;
  TEST_ASSERT_EQUAL_INT(1, skin_asset_find(assets, 3, "fonts/b.bin"));
}

void test_asset_find_match_last(void) {
  skin_asset_t assets[3];
  strncpy(assets[0].path, "fonts/a.bin", SKIN_ASSET_PATH_LEN);
  assets[0].type = SKIN_ASSET_FONT;
  strncpy(assets[1].path, "fonts/b.bin", SKIN_ASSET_PATH_LEN);
  assets[1].type = SKIN_ASSET_FONT;
  strncpy(assets[2].path, "images/bg.bin", SKIN_ASSET_PATH_LEN);
  assets[2].type = SKIN_ASSET_IMAGE;
  TEST_ASSERT_EQUAL_INT(2, skin_asset_find(assets, 3, "images/bg.bin"));
}

void test_asset_find_no_match(void) {
  skin_asset_t assets[2];
  strncpy(assets[0].path, "fonts/a.bin", SKIN_ASSET_PATH_LEN);
  assets[0].type = SKIN_ASSET_FONT;
  strncpy(assets[1].path, "fonts/b.bin", SKIN_ASSET_PATH_LEN);
  assets[1].type = SKIN_ASSET_FONT;
  TEST_ASSERT_EQUAL_INT(-1, skin_asset_find(assets, 2, "images/bg.bin"));
}

void test_asset_find_dedup_returns_existing(void) {
  skin_asset_t assets[2];
  strncpy(assets[0].path, "fonts/speed.bin", SKIN_ASSET_PATH_LEN);
  assets[0].type = SKIN_ASSET_FONT;
  strncpy(assets[1].path, "fonts/speed.bin", SKIN_ASSET_PATH_LEN);
  assets[1].type = SKIN_ASSET_FONT;
  /* Should return the first matching index */
  TEST_ASSERT_EQUAL_INT(0, skin_asset_find(assets, 2, "fonts/speed.bin"));
}

void test_asset_find_empty_path_no_match(void) {
  skin_asset_t assets[1];
  strncpy(assets[0].path, "fonts/a.bin", SKIN_ASSET_PATH_LEN);
  assets[0].type = SKIN_ASSET_FONT;
  TEST_ASSERT_EQUAL_INT(-1, skin_asset_find(assets, 1, ""));
}

/* ── skin_asset_free ────────────────────────────────────────────────────── */

/* font and img_dsc share a union, so freeing an image asset has to clear the
 * descriptor: skin_engine_get_image() re-instantiates it only while
 * img_dsc.data is NULL, and it points into the buffer being released. */
void test_asset_free_clears_image_descriptor(void) {
  skin_asset_runtime_t rt;
  memset(&rt, 0, sizeof(rt));
  rt.base.type = SKIN_ASSET_IMAGE;
  rt.psram_buf = heap_caps_malloc(64, MALLOC_CAP_SPIRAM);
  rt.size = 64;

  /* Stand in for the lazy init in skin_engine_get_image(). */
  rt.img_dsc.data = (const uint8_t *)rt.psram_buf + 12;
  rt.img_dsc.data_size = 64 - 12;
  memset(&rt.img_dsc.header, 0xAB, sizeof(rt.img_dsc.header));

  skin_asset_free(&rt);

  /* Compared whole rather than field by field: the header layout differs
   * between the real lv_image_dsc_t and the host stub, and "entirely zeroed"
   * is the property that matters either way. */
  lv_image_dsc_t zeroed;
  memset(&zeroed, 0, sizeof(zeroed));

  TEST_ASSERT_NULL(rt.psram_buf);
  TEST_ASSERT_EQUAL_MEMORY(&zeroed, &rt.img_dsc, sizeof(zeroed));
}

/* The font branch takes the other arm of the union; the whole thing must still
 * come out zeroed, or the slot's next image inherits garbage. */
void test_asset_free_clears_font_slot(void) {
  skin_asset_runtime_t rt;
  memset(&rt, 0, sizeof(rt));
  rt.base.type = SKIN_ASSET_FONT;
  rt.psram_buf = heap_caps_malloc(64, MALLOC_CAP_SPIRAM);
  rt.size = 64;
  rt.img_dsc.data = (const uint8_t *)rt.psram_buf;
  rt.img_dsc.data_size = 64;

  skin_asset_free(&rt);

  TEST_ASSERT_NULL(rt.psram_buf);
  TEST_ASSERT_NULL(rt.img_dsc.data);
  TEST_ASSERT_EQUAL_UINT32(0, rt.img_dsc.data_size);
}

/* Idempotent: unload can run on a partially-loaded or already-unloaded slot. */
void test_asset_free_twice_is_safe(void) {
  skin_asset_runtime_t rt;
  memset(&rt, 0, sizeof(rt));
  rt.base.type = SKIN_ASSET_IMAGE;
  rt.psram_buf = heap_caps_malloc(64, MALLOC_CAP_SPIRAM);
  rt.size = 64;
  rt.img_dsc.data = (const uint8_t *)rt.psram_buf;

  skin_asset_free(&rt);
  skin_asset_free(&rt);

  TEST_ASSERT_NULL(rt.psram_buf);
  TEST_ASSERT_NULL(rt.img_dsc.data);
}

/* The text the error screen shows for a failed load, boot and runtime alike. */
void test_load_error_str_maps_each_error(void) {
  TEST_ASSERT_EQUAL_STRING("missing file", skin_engine_load_error_str(ESP_ERR_NOT_FOUND));
  TEST_ASSERT_EQUAL_STRING("out of memory or too many assets", skin_engine_load_error_str(ESP_ERR_NO_MEM));
  TEST_ASSERT_EQUAL_STRING("asset too small or too large", skin_engine_load_error_str(ESP_ERR_INVALID_SIZE));
  TEST_ASSERT_EQUAL_STRING("corrupt asset", skin_engine_load_error_str(ESP_ERR_INVALID_ARG));
  TEST_ASSERT_EQUAL_STRING("load failed", skin_engine_load_error_str(ESP_FAIL));
}

/* The same for skin.json, which skin_engine_stage() reads before any asset. */
void test_stage_error_str_maps_each_error(void) {
  TEST_ASSERT_EQUAL_STRING("missing skin.json", skin_engine_stage_error_str(ESP_ERR_NOT_FOUND));
  TEST_ASSERT_EQUAL_STRING("out of memory", skin_engine_stage_error_str(ESP_ERR_NO_MEM));
  TEST_ASSERT_EQUAL_STRING("invalid skin.json", skin_engine_stage_error_str(ESP_ERR_INVALID_SIZE));
  TEST_ASSERT_EQUAL_STRING("invalid skin.json", skin_engine_stage_error_str(ESP_FAIL));
}

int main(void) {
  UNITY_BEGIN();

  /* font magic */
  RUN_TEST(test_font_magic_valid_correct);
  RUN_TEST(test_font_magic_exact_8_bytes);
  RUN_TEST(test_font_magic_null_buf);
  RUN_TEST(test_font_magic_zero_len);
  RUN_TEST(test_font_magic_len_too_small);
  RUN_TEST(test_font_magic_wrong_first_byte);
  RUN_TEST(test_font_magic_wrong_last_byte);
  RUN_TEST(test_font_magic_image_magic_not_found);

  /* image magic */
  RUN_TEST(test_image_magic_valid_correct);
  RUN_TEST(test_image_magic_null_buf);
  RUN_TEST(test_image_magic_len_too_small);
  RUN_TEST(test_image_magic_wrong_byte);
  RUN_TEST(test_image_magic_font_magic_not_image);

  /* image dims */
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

  /* asset find */
  RUN_TEST(test_asset_find_null_assets);
  RUN_TEST(test_asset_find_null_path);
  RUN_TEST(test_asset_find_zero_count);
  RUN_TEST(test_asset_find_match_first);
  RUN_TEST(test_asset_find_match_middle);
  RUN_TEST(test_asset_find_match_last);
  RUN_TEST(test_asset_find_no_match);
  RUN_TEST(test_asset_find_dedup_returns_existing);
  RUN_TEST(test_asset_find_empty_path_no_match);

  /* asset free */
  RUN_TEST(test_asset_free_clears_image_descriptor);
  RUN_TEST(test_asset_free_clears_font_slot);
  RUN_TEST(test_asset_free_twice_is_safe);

  /* load error text */
  RUN_TEST(test_load_error_str_maps_each_error);
  RUN_TEST(test_stage_error_str_maps_each_error);

  return UNITY_END();
}