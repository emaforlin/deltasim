/**
 * @file test_skin_switch.c
 * @brief Integration tests for runtime skin switching (skin_engine_stage /
 *        commit / switch / reload) against real LVGL.
 *
 * tests/ is LVGL-free by design, so this lives in the simulation build:
 * a headless display (no SDL), the real skin_engine, render_engine and
 * telemetry libraries, and throwaway skins built in the working directory
 * from the fonts and image of simulation/tests/fixtures/test_skin, plus small
 * images the tests write themselves. The flush callback keeps what was drawn,
 * so a test can read pixels back.
 *
 * Leaks (NFR-2) are counted by wrapping malloc/calloc/realloc/free at link
 * time (-Wl,--wrap, see simulation/CMakeLists.txt). LVGL is configured with
 * LV_STDLIB_CLIB and the desktop heap_caps_malloc() is malloc(), so every
 * allocation a skin makes — widgets, fonts, asset buffers, descriptors — goes
 * through the counter. That works on MinGW, where ASan does not.
 */

#include "lvgl.h"
#include "render_engine.h"
#include "skin_engine.h"
#include "telemetry_consumer.h"
#include "telemetry_protocol.h"
#include "unity.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef _WIN32
#include <direct.h>
#define make_dir(p) _mkdir(p)
#else
#define make_dir(p) mkdir((p), 0755)
#endif

#ifndef TEST_ASSETS_DIR
#error "TEST_ASSETS_DIR must point at simulation/tests/fixtures/test_skin"
#endif

#define ROOT "skin_switch_fixture"
#define DIR_A ROOT "/a"
#define DIR_B ROOT "/b"
#define DIR_BAD_JSON ROOT "/bad_json"
#define DIR_MISSING_ASSET ROOT "/missing_asset"
#define DIR_NOPE ROOT "/nope"
#define DIR_STRIP ROOT "/strip"
#define DIR_STRIP_BAD_RANGE ROOT "/strip_bad_range"
#define DIR_STRIP_MISSING_ASSET ROOT "/strip_missing_asset"
#define DIR_FUEL ROOT "/fuel"
#define DIR_ALPHA ROOT "/alpha"
#define DIR_BAD_CF ROOT "/bad_cf"

/* ── Allocation counter ─────────────────────────────────────────────────── */

void *__real_malloc(size_t size);
void *__real_calloc(size_t n, size_t size);
void *__real_realloc(void *ptr, size_t size);
void __real_free(void *ptr);

static long live_allocs;

void *__wrap_malloc(size_t size) {
	void *p = __real_malloc(size);
	if (p) {
		live_allocs++;
	}
	return p;
}

void *__wrap_calloc(size_t n, size_t size) {
	void *p = __real_calloc(n, size);
	if (p) {
		live_allocs++;
	}
	return p;
}

void *__wrap_realloc(void *ptr, size_t size) {
	void *p = __real_realloc(ptr, size);
	if (!ptr && p) {
		live_allocs++;
	} else if (ptr && size == 0) {
		live_allocs--;
	}
	return p;
}

void __wrap_free(void *ptr) {
	if (ptr) {
		live_allocs--;
	}
	__real_free(ptr);
}

/* ── Fixtures ───────────────────────────────────────────────────────────── */

static void remove_tree(const char *path) {
	DIR *dir = opendir(path);
	if (!dir) {
		unlink(path);
		return;
	}
	struct dirent *entry;
	while ((entry = readdir(dir)) != NULL) {
		if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
			continue;
		}
		char child[512];
		snprintf(child, sizeof(child), "%s/%s", path, entry->d_name);
		struct stat st;
		if (stat(child, &st) == 0 && S_ISDIR(st.st_mode)) {
			remove_tree(child);
		} else {
			unlink(child);
		}
	}
	closedir(dir);
	rmdir(path);
}

static void write_file(const char *path, const char *contents) {
	FILE *f = fopen(path, "wb");
	TEST_ASSERT_NOT_NULL_MESSAGE(f, path);
	fputs(contents, f);
	fclose(f);
}

static void write_bytes(const char *path, const uint8_t *bytes, size_t len) {
	FILE *f = fopen(path, "wb");
	TEST_ASSERT_NOT_NULL_MESSAGE(f, path);
	TEST_ASSERT_EQUAL_size_t(len, fwrite(bytes, 1, len, f));
	fclose(f);
}

/* An 8x8 image laid out the way the skin editor writes one (stride w * 2,
 * flags 0, the alpha plane after the colors): white, its left half at alpha 0
 * and its right half at alpha 255. Any @p cf other than RGB565A8 gets the same
 * bytes, which is all a refusal needs. */
#define HALF_IMAGE_SIDE 8
static void write_half_transparent_image(const char *path, lv_color_format_t cf) {
	enum { W = HALF_IMAGE_SIDE, H = HALF_IMAGE_SIDE, HEADER = 12 };
	uint8_t img[HEADER + W * H * 3];
	memset(img, 0, HEADER);
	img[0] = 0x19; /* LV_IMAGE_HEADER_MAGIC */
	img[1] = (uint8_t)cf;
	img[4] = W;
	img[6] = H;
	img[8] = W * 2;
	memset(&img[HEADER], 0xFF, W * H * 2);
	uint8_t *alpha = &img[HEADER + W * H * 2];
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			alpha[y * W + x] = (x < W / 2) ? 0x00 : 0xFF;
		}
	}
	write_bytes(path, img, sizeof(img));
}

static void copy_file(const char *from, const char *to) {
	FILE *in = fopen(from, "rb");
	TEST_ASSERT_NOT_NULL_MESSAGE(in, from);
	FILE *out = fopen(to, "wb");
	TEST_ASSERT_NOT_NULL_MESSAGE(out, to);
	char buf[4096];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
		fwrite(buf, 1, n, out);
	}
	fclose(in);
	fclose(out);
}

/* Screen 0: a font-backed label bound to RPM and an image. */
static const char *SKIN_A_JSON = "{\"schema_version\":1,\"name\":\"A\",\"resolution\":[1024,600],\"pages\":[{"
								 "\"name\":\"A0\",\"bg_color\":\"#FF000000\",\"widgets\":["
								 "{\"type\":\"label\",\"x\":10,\"y\":10,\"w\":200,\"h\":30,\"text_color\":\"#FFFFFFFF\","
								 "\"font\":\"fonts/inter_14.bin\",\"binding\":\"powertrain.rpm\",\"format\":\"uint16\","
								 "\"static_text\":\"0\"},"
								 "{\"type\":\"image\",\"x\":10,\"y\":60,\"w\":100,\"h\":100,\"src\":\"assets/logo.bin\"}"
								 "]}]}";

/* Two pages, a different font, two bindings. */
static const char *SKIN_B_JSON = "{\"schema_version\":1,\"name\":\"B\",\"resolution\":[1024,600],\"pages\":["
								 "{\"name\":\"B0\",\"bg_color\":\"#FF202020\",\"widgets\":["
								 "{\"type\":\"label\",\"x\":10,\"y\":10,\"w\":200,\"h\":30,\"text_color\":\"#FFFFCC00\","
								 "\"font\":\"fonts/inter_16.bin\",\"binding\":\"powertrain.gear\",\"format\":\"gear\","
								 "\"static_text\":\"N\"},"
								 "{\"type\":\"rect\",\"x\":0,\"y\":100,\"w\":1024,\"h\":4,\"bg_color\":\"#FFFF0000\"}"
								 "]},"
								 "{\"name\":\"B1\",\"bg_color\":\"#FF000040\",\"widgets\":["
								 "{\"type\":\"label\",\"x\":10,\"y\":10,\"w\":200,\"h\":30,\"text_color\":\"#FFFFFFFF\","
								 "\"binding\":\"powertrain.rpm\",\"format\":\"uint16\",\"static_text\":\"0\"}"
								 "]}]}";

/* Parses fine, so it passes staging; fails only once assets load. */
static const char *SKIN_MISSING_ASSET_JSON =
	"{\"schema_version\":1,\"name\":\"Missing\",\"resolution\":[1024,600],\"pages\":[{"
	"\"name\":\"M0\",\"bg_color\":\"#FF000000\",\"widgets\":["
	"{\"type\":\"label\",\"x\":10,\"y\":10,\"w\":200,\"h\":30,\"text_color\":\"#FFFFFFFF\","
	"\"font\":\"fonts/nope.bin\",\"static_text\":\"x\"}"
	"]}]}";

/* #93: an outside-in led_strip with every new key, next to a left-to-right one. */
#define LED_STRIP_WIDGET(extra)                                                                                      \
	"{\"type\":\"led_strip\",\"x\":40,\"y\":20,\"w\":900,\"h\":30,\"binding\":\"powertrain.rpm\","                   \
	"\"min_val\":1000,\"max_val\":8000,\"led_count\":8,\"gap\":4,\"bg_color_off\":\"#FF222222\","                    \
	"\"thresholds\":[{\"value\":1000,\"color\":\"#FF00FF00\"},{\"value\":5000,\"color\":\"#FFFFFF00\"},"            \
	"{\"value\":7000,\"color\":\"#FFFF0000\"}],\"blink\":{\"blink_above\":7500,\"blink_color\":\"#FFFFFFFF\"}" extra "}"

static const char *SKIN_STRIP_JSON =
	"{\"schema_version\":1,\"name\":\"Strip\",\"resolution\":[1024,600],\"pages\":[{"
	"\"name\":\"S0\",\"bg_color\":\"#FF000000\",\"widgets\":[" LED_STRIP_WIDGET(
		",\"fill_mode\":\"outside_in\",\"leds\":[\"#FF00FF00\",\"#FF00FF00\",\"#FFFFFF00\",\"#FFFF0000\"]") ","
	"{\"type\":\"led_strip\",\"x\":40,\"y\":80,\"w\":400,\"h\":20,\"binding\":\"powertrain.speed_kph\","
	"\"min_val\":0,\"max_val\":300,\"led_count\":8,\"fill_mode\":\"left_to_right\","
	"\"thresholds\":[{\"value\":0,\"color\":\"#FF00FF00\"}]}"
	"]}]}";

/* Rejected at stage: min_val >= max_val would divide by zero in the callback. */
static const char *SKIN_STRIP_BAD_RANGE_JSON =
	"{\"schema_version\":1,\"name\":\"StripBadRange\",\"resolution\":[1024,600],\"pages\":[{"
	"\"name\":\"R0\",\"bg_color\":\"#FF000000\",\"widgets\":["
	"{\"type\":\"led_strip\",\"x\":40,\"y\":20,\"w\":900,\"h\":30,\"binding\":\"powertrain.rpm\","
	"\"min_val\":8000,\"max_val\":8000,\"led_count\":8,"
	"\"thresholds\":[{\"value\":0,\"color\":\"#FF00FF00\"}]}"
	"]}]}";

/* Valid strip, so it passes staging; the font is missing, so it rolls back. */
static const char *SKIN_STRIP_MISSING_ASSET_JSON =
	"{\"schema_version\":1,\"name\":\"StripMissing\",\"resolution\":[1024,600],\"pages\":[{"
	"\"name\":\"SM0\",\"bg_color\":\"#FF000000\",\"widgets\":[" LED_STRIP_WIDGET("") ","
	"{\"type\":\"label\",\"x\":10,\"y\":100,\"w\":200,\"h\":30,\"text_color\":\"#FFFFFFFF\","
	"\"font\":\"fonts/nope.bin\",\"static_text\":\"x\"}"
	"]}]}";

/* One label bound to the stint's fuel used (#110). */
static const char *SKIN_FUEL_JSON =
	"{\"schema_version\":1,\"name\":\"Fuel\",\"resolution\":[1024,600],\"pages\":[{"
	"\"name\":\"F0\",\"bg_color\":\"#FF000000\",\"widgets\":["
	"{\"type\":\"label\",\"x\":10,\"y\":10,\"w\":200,\"h\":30,\"text_color\":\"#FFFFFFFF\","
	"\"binding\":\"powertrain.fuel_used\",\"static_text\":\"-\"}"
	"]}]}";

/* One image over an opaque blue page (#105). The test writes the image: an
 * RGB565A8 one for "alpha", an ARGB8888 one, outside the allowlist, for
 * "bad_cf". */
#define ALPHA_IMAGE_X 100
#define ALPHA_IMAGE_Y 100
static const char *SKIN_ALPHA_JSON =
	"{\"schema_version\":1,\"name\":\"Alpha\",\"resolution\":[1024,600],\"pages\":[{"
	"\"name\":\"T0\",\"bg_color\":\"#0000FFFF\",\"widgets\":["
	"{\"type\":\"image\",\"x\":100,\"y\":100,\"w\":8,\"h\":8,\"src\":\"assets/half.bin\"}"
	"]}]}";

#define A_BINDINGS 1
#define B_BINDINGS 2
#define STRIP_BINDINGS 2
#define STRIP_LEDS 8

static void make_skin_a(void) {
	make_dir(DIR_A);
	make_dir(DIR_A "/fonts");
	make_dir(DIR_A "/assets");
	write_file(DIR_A "/skin.json", SKIN_A_JSON);
	copy_file(TEST_ASSETS_DIR "/fonts/inter_14.bin", DIR_A "/fonts/inter_14.bin");
	copy_file(TEST_ASSETS_DIR "/assets/porsche_logo.bin", DIR_A "/assets/logo.bin");
}

static void make_fixtures(void) {
	remove_tree(ROOT);
	make_dir(ROOT);

	make_skin_a();

	make_dir(DIR_B);
	make_dir(DIR_B "/fonts");
	write_file(DIR_B "/skin.json", SKIN_B_JSON);
	copy_file(TEST_ASSETS_DIR "/fonts/inter_16.bin", DIR_B "/fonts/inter_16.bin");

	make_dir(DIR_BAD_JSON);
	write_file(DIR_BAD_JSON "/skin.json", "{ \"schema_version\": 1, \"pages\": [ ");

	make_dir(DIR_MISSING_ASSET);
	make_dir(DIR_MISSING_ASSET "/fonts");
	write_file(DIR_MISSING_ASSET "/skin.json", SKIN_MISSING_ASSET_JSON);

	make_dir(DIR_STRIP);
	write_file(DIR_STRIP "/skin.json", SKIN_STRIP_JSON);

	make_dir(DIR_STRIP_BAD_RANGE);
	write_file(DIR_STRIP_BAD_RANGE "/skin.json", SKIN_STRIP_BAD_RANGE_JSON);

	make_dir(DIR_STRIP_MISSING_ASSET);
	make_dir(DIR_STRIP_MISSING_ASSET "/fonts");
	write_file(DIR_STRIP_MISSING_ASSET "/skin.json", SKIN_STRIP_MISSING_ASSET_JSON);

	make_dir(DIR_FUEL);
	write_file(DIR_FUEL "/skin.json", SKIN_FUEL_JSON);

	make_dir(DIR_ALPHA);
	make_dir(DIR_ALPHA "/assets");
	write_file(DIR_ALPHA "/skin.json", SKIN_ALPHA_JSON);
	write_half_transparent_image(DIR_ALPHA "/assets/half.bin", LV_COLOR_FORMAT_RGB565A8);

	make_dir(DIR_BAD_CF);
	make_dir(DIR_BAD_CF "/assets");
	write_file(DIR_BAD_CF "/skin.json", SKIN_ALPHA_JSON);
	write_half_transparent_image(DIR_BAD_CF "/assets/half.bin", LV_COLOR_FORMAT_ARGB8888);
}

/* Make missing_asset loadable by supplying the font it asks for. */
static void fix_missing_asset(void) {
	copy_file(TEST_ASSETS_DIR "/fonts/inter_14.bin", DIR_MISSING_ASSET "/fonts/nope.bin");
}

static bool ends_with(const char *s, const char *suffix) {
	size_t ls = strlen(s), lx = strlen(suffix);
	return ls >= lx && strcmp(s + ls - lx, suffix) == 0;
}

/* ── Headless LVGL ──────────────────────────────────────────────────────── */

static lv_display_t *display;
static lv_obj_t *blank_screen;
static uint8_t draw_buf[1024 * 40 * 4];

/* What the last frame put on the panel, as the display holds it (RGB565). */
#define FB_W 1024
#define FB_H 600
static uint16_t framebuffer[FB_H][FB_W];

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map) {
	const int32_t w = lv_area_get_width(area);
	const uint32_t stride = lv_draw_buf_width_to_stride((uint32_t)w, lv_display_get_color_format(disp));
	if (area->x1 >= 0 && area->x2 < FB_W) {
		for (int32_t y = area->y1; y <= area->y2 && y < FB_H; y++) {
			if (y >= 0) {
				memcpy(&framebuffer[y][area->x1], px_map + (size_t)(y - area->y1) * stride,
					   (size_t)w * sizeof(uint16_t));
			}
		}
	}
	lv_display_flush_ready(disp);
}

/* Draw one full frame. Every font glyph and image pixel the skin references
 * is read here, so a teardown that freed something still on screen shows up
 * as a crash (or, under ASan, a use-after-free) at this call. */
static void render_frame(void) {
	lv_obj_invalidate(lv_screen_active());
	lv_refr_now(display);
}

/* ── Per-test engine ────────────────────────────────────────────────────── */

static render_engine_t render;
static skin_engine_t engine;

void setUp(void) {
	make_fixtures();
	render_engine_init(&render);
	TEST_ASSERT_EQUAL(ESP_OK, skin_engine_init(&engine, &render, "", NULL));
}

void tearDown(void) {
	skin_engine_unload(&engine);
	/* The placeholder outlives skins by design; the test owns its lifetime.
	 * Move LVGL off it before deleting it. */
	lv_screen_load(blank_screen);
	if (engine.placeholder) {
		lv_obj_delete(engine.placeholder);
	}
	memset(&engine, 0, sizeof(engine));
	remove_tree(ROOT);
}

static skin_switch_result_t switch_to(const char *dir) { return skin_engine_switch(&engine, dir, NULL); }

static void assert_skin_on_screen(const char *dir_suffix, uint8_t pages, size_t bindings) {
	TEST_ASSERT_TRUE(engine.loaded);
	TEST_ASSERT_FALSE(engine.fallback_active);
	TEST_ASSERT_TRUE_MESSAGE(ends_with(engine.skin_dir, dir_suffix), engine.skin_dir);
	TEST_ASSERT_EQUAL_UINT8(pages, engine.page_count);
	TEST_ASSERT_EQUAL_UINT8(0, engine.active_page);
	TEST_ASSERT_EQUAL_PTR(engine.pages[0], lv_screen_active());
	TEST_ASSERT_EQUAL_size_t(bindings, render.count);
	TEST_ASSERT_NULL(engine.desc);
}

/* ── Tests ──────────────────────────────────────────────────────────────── */

void test_switch_from_nothing_then_a_to_b(void) {
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_A));
	assert_skin_on_screen("/a", 1, A_BINDINGS);
	render_frame();

	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_B));
	assert_skin_on_screen("/b", 2, B_BINDINGS);
	render_frame();
}

/* FR-8 precondition: the switch lands on screen 0 even if the old skin was
 * showing another one. */
void test_switch_resets_to_screen_zero(void) {
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_B));
	skin_engine_show_page(&engine, 1);
	TEST_ASSERT_EQUAL_UINT8(1, engine.active_page);

	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_A));
	assert_skin_on_screen("/a", 1, A_BINDINGS);
}

/* FR-4: rejected at stage time, the current skin is not even touched. */
void test_bad_json_is_rejected_and_current_skin_untouched(void) {
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_A));
	lv_obj_t *screen_before = engine.pages[0];

	esp_err_t stage_err = ESP_OK;
	TEST_ASSERT_EQUAL(SKIN_SWITCH_REJECTED, skin_engine_switch(&engine, DIR_BAD_JSON, &stage_err));
	TEST_ASSERT_EQUAL(ESP_FAIL, stage_err);

	TEST_ASSERT_EQUAL_PTR(screen_before, engine.pages[0]);
	assert_skin_on_screen("/a", 1, A_BINDINGS);
	render_frame();
}

void test_missing_dir_is_rejected(void) {
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_A));
	lv_obj_t *screen_before = engine.pages[0];

	esp_err_t stage_err = ESP_OK;
	TEST_ASSERT_EQUAL(SKIN_SWITCH_REJECTED, skin_engine_switch(&engine, DIR_NOPE, &stage_err));
	TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, stage_err);
	TEST_ASSERT_EQUAL_PTR(screen_before, engine.pages[0]);
}

/* FR-5: passes staging, fails on the asset, and A comes back. */
void test_missing_asset_rolls_back_to_previous(void) {
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_A));

	TEST_ASSERT_EQUAL(SKIN_SWITCH_ROLLED_BACK, switch_to(DIR_MISSING_ASSET));
	assert_skin_on_screen("/a", 1, A_BINDINGS);
	render_frame();
}

/* FR-6: the rollback target is gone too, so the error screen goes up. */
void test_failed_rollback_shows_error_screen(void) {
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_A));
	remove_tree(DIR_A);

	TEST_ASSERT_EQUAL(SKIN_SWITCH_FAILED, switch_to(DIR_MISSING_ASSET));
	TEST_ASSERT_TRUE(engine.fallback_active);
	TEST_ASSERT_FALSE(engine.loaded);
	TEST_ASSERT_EQUAL_UINT8(0, engine.page_count);
	TEST_ASSERT_EQUAL_size_t(0, render.count);
	TEST_ASSERT_NOT_NULL(engine.placeholder);
	TEST_ASSERT_EQUAL_PTR(engine.placeholder, lv_screen_active());
	TEST_ASSERT_FALSE(lv_obj_has_flag(engine.placeholder_label, LV_OBJ_FLAG_HIDDEN));
	TEST_ASSERT_NOT_NULL(strstr(lv_label_get_text(engine.placeholder_label), "missing_asset"));
	/* The failed skin stays current, so a reload retries it. */
	TEST_ASSERT_TRUE(ends_with(engine.skin_dir, "/missing_asset"));
	render_frame();

	/* Recoverable without a reboot. */
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_B));
	assert_skin_on_screen("/b", 2, B_BINDINGS);
}

/* No previous skin to fall back to: straight to the error screen. */
void test_failure_from_empty_engine_shows_error_screen(void) {
	TEST_ASSERT_EQUAL(SKIN_SWITCH_FAILED, switch_to(DIR_MISSING_ASSET));
	TEST_ASSERT_TRUE(engine.fallback_active);
	TEST_ASSERT_EQUAL_PTR(engine.placeholder, lv_screen_active());
}

/* FR-7 */
void test_same_skin_is_a_noop(void) {
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_B));
	lv_obj_t *screen_before = engine.pages[0];

	TEST_ASSERT_EQUAL(SKIN_SWITCH_NOOP, switch_to(DIR_B));
	TEST_ASSERT_EQUAL_PTR(screen_before, engine.pages[0]);
	assert_skin_on_screen("/b", 2, B_BINDINGS);
}

/* FR-7 exception: from the error screen the same name is retried. */
void test_same_skin_from_error_screen_retries(void) {
	TEST_ASSERT_EQUAL(SKIN_SWITCH_FAILED, switch_to(DIR_MISSING_ASSET));
	fix_missing_asset();

	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_MISSING_ASSET));
	assert_skin_on_screen("/missing_asset", 1, 0);
}

/* FR-2: reload rebuilds and picks up edits. */
void test_reload_picks_up_edits(void) {
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_A));
	TEST_ASSERT_EQUAL_size_t(A_BINDINGS, render.count);

	/* Rewrite A's JSON with B's layout (fonts copied over so it loads). */
	copy_file(TEST_ASSETS_DIR "/fonts/inter_16.bin", DIR_A "/fonts/inter_16.bin");
	write_file(DIR_A "/skin.json", SKIN_B_JSON);

	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, skin_engine_reload(&engine, NULL));
	assert_skin_on_screen("/a", 2, B_BINDINGS);
	render_frame();
}

/* Broken edit: the JSON check keeps the current skin up. */
void test_reload_with_broken_json_keeps_skin(void) {
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_A));
	lv_obj_t *screen_before = engine.pages[0];
	write_file(DIR_A "/skin.json", "{ broken");

	esp_err_t stage_err = ESP_OK;
	TEST_ASSERT_EQUAL(SKIN_SWITCH_REJECTED, skin_engine_reload(&engine, &stage_err));
	TEST_ASSERT_EQUAL(ESP_FAIL, stage_err);
	TEST_ASSERT_EQUAL_PTR(screen_before, engine.pages[0]);
	assert_skin_on_screen("/a", 1, A_BINDINGS);
}

/* A reload cannot roll back to itself: broken asset means error screen. */
void test_reload_with_missing_asset_shows_error_screen(void) {
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_A));
	unlink(DIR_A "/fonts/inter_14.bin");

	TEST_ASSERT_EQUAL(SKIN_SWITCH_FAILED, skin_engine_reload(&engine, NULL));
	TEST_ASSERT_TRUE(engine.fallback_active);

	/* Fix it and reload from the error screen. */
	copy_file(TEST_ASSETS_DIR "/fonts/inter_14.bin", DIR_A "/fonts/inter_14.bin");
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, skin_engine_reload(&engine, NULL));
	assert_skin_on_screen("/a", 1, A_BINDINGS);
}

void test_reload_without_a_skin_is_rejected(void) {
	esp_err_t stage_err = ESP_OK;
	TEST_ASSERT_EQUAL(SKIN_SWITCH_REJECTED, skin_engine_reload(&engine, &stage_err));
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, stage_err);
}

void test_stage_rejects_overlong_path(void) {
	char dir[SKIN_DIR_MAX + 8];
	memset(dir, 'x', sizeof(dir) - 1);
	dir[sizeof(dir) - 1] = '\0';

	skin_staged_t staged;
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE, skin_engine_stage(dir, &staged));
	TEST_ASSERT_NULL(staged.desc);
}

/* A staged skin that is never committed must not leak its descriptor. */
void test_stage_then_discard_frees_everything(void) {
	long before = live_allocs;
	skin_staged_t staged;
	TEST_ASSERT_EQUAL(ESP_OK, skin_engine_stage(DIR_B, &staged));
	TEST_ASSERT_NOT_NULL(staged.desc);
	/* Proves the --wrap counter is live; otherwise every leak check in this
	 * file would pass vacuously. */
	TEST_ASSERT_GREATER_THAN_INT32(before, live_allocs);
	skin_staged_discard(&staged);
	TEST_ASSERT_NULL(staged.desc);
	TEST_ASSERT_EQUAL_INT32(before, live_allocs);
}

/* The boot path: stage, load the staged assets with no LVGL, then build. */
void test_load_staged_assets_then_build(void) {
	skin_staged_t staged;
	TEST_ASSERT_EQUAL(ESP_OK, skin_engine_stage(DIR_A, &staged));
	TEST_ASSERT_EQUAL(ESP_OK, skin_engine_load_staged_assets(&engine, &staged));
	TEST_ASSERT_NULL(staged.desc);
	TEST_ASSERT_NOT_NULL(engine.desc);
	TEST_ASSERT_EQUAL_STRING(DIR_A, engine.skin_dir);
	TEST_ASSERT_FALSE(engine.loaded);

	TEST_ASSERT_EQUAL(ESP_OK, skin_engine_build_ui(&engine));
	assert_skin_on_screen("/a", 1, A_BINDINGS);
}

/* A missing asset frees the descriptor and whatever assets had loaded. */
void test_load_staged_assets_failure_frees_everything(void) {
	long before = live_allocs;
	skin_staged_t staged;
	TEST_ASSERT_EQUAL(ESP_OK, skin_engine_stage(DIR_MISSING_ASSET, &staged));
	TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, skin_engine_load_staged_assets(&engine, &staged));
	TEST_ASSERT_NULL(staged.desc);
	TEST_ASSERT_NULL(engine.desc);
	TEST_ASSERT_EQUAL_UINT8(0, engine.asset_count);
	TEST_ASSERT_EQUAL_STRING(DIR_MISSING_ASSET, engine.skin_dir);
	TEST_ASSERT_EQUAL_INT32(before, live_allocs);
}

void test_load_staged_assets_rejects_an_empty_stage(void) {
	skin_staged_t staged = {0};
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, skin_engine_load_staged_assets(&engine, &staged));
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, skin_engine_load_staged_assets(&engine, NULL));
	TEST_ASSERT_NULL(engine.desc);
}

/* NFR-2: 100 switches — including rollbacks and rejections — end where they
 * started. The first cycle is a warm-up: LVGL creates some state lazily on
 * first use (style caches, the placeholder), which is not a leak. */
/* ── Injected LVGL lock ─────────────────────────────────────────────────── */

static int lock_depth;
static int lock_calls;

static bool count_lock(int timeout_ms) {
	TEST_ASSERT_LESS_THAN_INT(0, timeout_ms); /* waits forever */
	lock_depth++;
	lock_calls++;
	return true;
}

static void count_unlock(void) { lock_depth--; }

void test_init_rejects_half_a_lock(void) {
	const skin_engine_lock_ops_t lock_only = {.lock = count_lock};
	const skin_engine_lock_ops_t unlock_only = {.unlock = count_unlock};
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, skin_engine_init(&engine, &render, DIR_A, &lock_only));
	TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, skin_engine_init(&engine, &render, DIR_A, &unlock_only));
}

void test_load_takes_the_injected_lock_once(void) {
	const skin_engine_lock_ops_t lock = {.lock = count_lock, .unlock = count_unlock};
	lock_depth = 0;
	lock_calls = 0;
	TEST_ASSERT_EQUAL(ESP_OK, skin_engine_init(&engine, &render, DIR_A, &lock));

	TEST_ASSERT_EQUAL(ESP_OK, skin_engine_load(&engine));
	assert_skin_on_screen("/a", 1, A_BINDINGS);
	TEST_ASSERT_EQUAL_INT(1, lock_calls);
	TEST_ASSERT_EQUAL_INT(0, lock_depth);
}

void test_repeated_switching_does_not_leak(void) {
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_A));
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_B));
	TEST_ASSERT_EQUAL(SKIN_SWITCH_ROLLED_BACK, switch_to(DIR_MISSING_ASSET));
	TEST_ASSERT_EQUAL(SKIN_SWITCH_REJECTED, switch_to(DIR_BAD_JSON));
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, skin_engine_reload(&engine, NULL));
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_A));
	render_frame();
	long baseline = live_allocs;

	for (int i = 0; i < 100; i++) {
		TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_B));
		render_frame();
		if (i % 10 == 0) {
			TEST_ASSERT_EQUAL(SKIN_SWITCH_ROLLED_BACK, switch_to(DIR_MISSING_ASSET));
			TEST_ASSERT_EQUAL(SKIN_SWITCH_REJECTED, switch_to(DIR_BAD_JSON));
			TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, skin_engine_reload(&engine, NULL));
		}
		TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_A));
		render_frame();
	}

	TEST_ASSERT_EQUAL_INT32(baseline, live_allocs);
}

/* ── led_strip (#93) ────────────────────────────────────────────────────── */

/* The strip skin builds both strips, one LED child each, and switching to it
 * and back ends where it started: the strip configs die with their widgets. */
void test_led_strip_skin_switches_without_leaking(void) {
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_A));
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_STRIP));
	assert_skin_on_screen("/strip", 1, STRIP_BINDINGS);
	lv_obj_t *strip = lv_obj_get_child(engine.pages[0], 0);
	TEST_ASSERT_NOT_NULL(strip);
	TEST_ASSERT_EQUAL_UINT32(STRIP_LEDS, lv_obj_get_child_count(strip));
	TEST_ASSERT_NOT_NULL(lv_obj_get_user_data(strip));
	render_frame();
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_A));
	render_frame();
	long baseline = live_allocs;

	for (int i = 0; i < 10; i++) {
		TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_STRIP));
		render_engine_refresh_all(&render);
		render_engine_tick(&render, (uint32_t)i * 200u);
		render_frame();
		TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_A));
		render_frame();
	}

	TEST_ASSERT_EQUAL_INT32(baseline, live_allocs);
}

/* min_val >= max_val fails at stage: the current skin is not touched and no
 * error screen goes up. */
void test_led_strip_bad_range_is_rejected_at_stage(void) {
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_A));
	lv_obj_t *screen_before = engine.pages[0];

	esp_err_t stage_err = ESP_OK;
	TEST_ASSERT_EQUAL(SKIN_SWITCH_REJECTED, skin_engine_switch(&engine, DIR_STRIP_BAD_RANGE, &stage_err));
	TEST_ASSERT_EQUAL(ESP_FAIL, stage_err);

	TEST_ASSERT_EQUAL_PTR(screen_before, engine.pages[0]);
	assert_skin_on_screen("/a", 1, A_BINDINGS);
	render_frame();
}

/* A valid strip skin whose font is missing rolls back to the previous skin,
 * and the strip it had already built is freed with the rest. */
void test_led_strip_missing_asset_rolls_back_without_leaking(void) {
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_A));
	TEST_ASSERT_EQUAL(SKIN_SWITCH_ROLLED_BACK, switch_to(DIR_STRIP_MISSING_ASSET));
	render_frame();
	long baseline = live_allocs;

	for (int i = 0; i < 10; i++) {
		TEST_ASSERT_EQUAL(SKIN_SWITCH_ROLLED_BACK, switch_to(DIR_STRIP_MISSING_ASSET));
		assert_skin_on_screen("/a", 1, A_BINDINGS);
		render_frame();
	}

	TEST_ASSERT_EQUAL_INT32(baseline, live_allocs);
}

/* ── powertrain.fuel_used (#110) ────────────────────────────────────────── */

/* Frame a powertrain payload of @p len bytes and push it through the parser
 * one byte at a time, as the UART task does. */
static void feed_powertrain(const telemetry_powertrain_t *pt, uint8_t len) {
	uint8_t frame[TELEMETRY_MAX_FRAME_SIZE];
	frame[0] = TELEMETRY_START_BYTE_1;
	frame[1] = TELEMETRY_START_BYTE_2;
	frame[2] = TELEM_PKT_POWERTRAIN;
	frame[3] = len;
	memcpy(&frame[4], pt, len);
	frame[4 + len] = telemetry_crc8(&frame[2], (uint8_t)(len + 2));
	for (size_t i = 0; i < (size_t)len + 5; i++) {
		telemetry_consumer_feed_byte(frame[i]);
	}
}

/* A skin binds fuel_used like any powertrain key: the label shows the stint
 * in liters, and "--" when an exporter from before #110 sends no such field
 * while still driving the rest of the packet. */
void test_fuel_used_label_shows_the_stint(void) {
	telemetry_consumer_init();
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_FUEL));
	assert_skin_on_screen("/fuel", 1, 1);
	lv_obj_t *label = lv_obj_get_child(engine.pages[0], 0);
	TEST_ASSERT_NOT_NULL(label);
	TEST_ASSERT_EQUAL_STRING("-", lv_label_get_text(label));

	telemetry_powertrain_t pt;
	memset(&pt, 0, sizeof(pt));
	pt.fuel_remaining = 61.0f;
	pt.fuel_used = 12.34f;
	feed_powertrain(&pt, sizeof(pt));
	render_engine_poll_telemetry(&render);
	TEST_ASSERT_EQUAL_STRING("12.3", lv_label_get_text(label));
	render_frame();

	feed_powertrain(&pt, TELEM_POWERTRAIN_MIN_PAYLOAD);
	render_engine_poll_telemetry(&render);
	TEST_ASSERT_EQUAL_STRING("--", lv_label_get_text(label));
	render_frame();
}

/* ── Image color formats (#105) ─────────────────────────────────────────── */

/* An RGB565A8 image keeps its alpha on screen: the page shows through the
 * transparent half, and the opaque half is the image's own white. Alpha 0 and
 * 255 blend exactly, so the pixels compare equal. */
void test_rgb565a8_image_shows_page_through_transparent_pixels(void) {
	TEST_ASSERT_EQUAL(LV_COLOR_FORMAT_RGB565, lv_display_get_color_format(display));
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_ALPHA));
	assert_skin_on_screen("/alpha", 1, 0);
	render_frame();

	const uint16_t page_blue = 0x001F; /* #0000FF in RGB565 */
	const uint16_t white = 0xFFFF;
	const int x = ALPHA_IMAGE_X, y = ALPHA_IMAGE_Y + 2;
	TEST_ASSERT_EQUAL_HEX16_MESSAGE(page_blue, framebuffer[ALPHA_IMAGE_Y - 1][x + 6], "page above the image");
	TEST_ASSERT_EQUAL_HEX16_MESSAGE(page_blue, framebuffer[y][x + 1], "transparent half");
	TEST_ASSERT_EQUAL_HEX16_MESSAGE(white, framebuffer[y][x + HALF_IMAGE_SIDE - 2], "opaque half");
}

/* A color format outside the allowlist fails the asset load, so the previous
 * skin comes back... */
void test_unsupported_image_format_rolls_back(void) {
	TEST_ASSERT_EQUAL(SKIN_SWITCH_OK, switch_to(DIR_A));
	TEST_ASSERT_EQUAL(SKIN_SWITCH_ROLLED_BACK, switch_to(DIR_BAD_CF));
	assert_skin_on_screen("/a", 1, A_BINDINGS);
	render_frame();
}

/* ...and with nothing to roll back to, the error screen gives the reason. */
void test_unsupported_image_format_shows_its_reason(void) {
	TEST_ASSERT_EQUAL(SKIN_SWITCH_FAILED, switch_to(DIR_BAD_CF));
	TEST_ASSERT_TRUE(engine.fallback_active);
	TEST_ASSERT_EQUAL_PTR(engine.placeholder, lv_screen_active());
	const char *text = lv_label_get_text(engine.placeholder_label);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(text, "(unsupported image format)"), text);
	render_frame();
}

int main(void) {
	lv_init();
	display = lv_display_create(1024, 600);
	lv_display_set_buffers(display, draw_buf, NULL, sizeof(draw_buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
	lv_display_set_flush_cb(display, flush_cb);
	blank_screen = lv_screen_active();

	UNITY_BEGIN();

	RUN_TEST(test_switch_from_nothing_then_a_to_b);
	RUN_TEST(test_switch_resets_to_screen_zero);
	RUN_TEST(test_bad_json_is_rejected_and_current_skin_untouched);
	RUN_TEST(test_missing_dir_is_rejected);
	RUN_TEST(test_missing_asset_rolls_back_to_previous);
	RUN_TEST(test_failed_rollback_shows_error_screen);
	RUN_TEST(test_failure_from_empty_engine_shows_error_screen);
	RUN_TEST(test_same_skin_is_a_noop);
	RUN_TEST(test_same_skin_from_error_screen_retries);
	RUN_TEST(test_reload_picks_up_edits);
	RUN_TEST(test_reload_with_broken_json_keeps_skin);
	RUN_TEST(test_reload_with_missing_asset_shows_error_screen);
	RUN_TEST(test_reload_without_a_skin_is_rejected);
	RUN_TEST(test_stage_rejects_overlong_path);
	RUN_TEST(test_stage_then_discard_frees_everything);
	RUN_TEST(test_load_staged_assets_then_build);
	RUN_TEST(test_load_staged_assets_failure_frees_everything);
	RUN_TEST(test_load_staged_assets_rejects_an_empty_stage);
	RUN_TEST(test_init_rejects_half_a_lock);
	RUN_TEST(test_load_takes_the_injected_lock_once);
	RUN_TEST(test_repeated_switching_does_not_leak);
	RUN_TEST(test_led_strip_skin_switches_without_leaking);
	RUN_TEST(test_led_strip_bad_range_is_rejected_at_stage);
	RUN_TEST(test_led_strip_missing_asset_rolls_back_without_leaking);
	RUN_TEST(test_fuel_used_label_shows_the_stint);
	RUN_TEST(test_rgb565a8_image_shows_page_through_transparent_pixels);
	RUN_TEST(test_unsupported_image_format_rolls_back);
	RUN_TEST(test_unsupported_image_format_shows_its_reason);

	return UNITY_END();
}
