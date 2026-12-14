/**
 * @file test_dash_app.c
 * @brief Unit tests for dash_app: the boot sequence (skin choice, fallbacks,
 *        error texts) and dash_app_dispatch() — every system-command opcode,
 *        malformed and unknown frames, the screen wrap-around, the skin
 *        switch sequence and its hooks, and when .active is written.
 *
 * The LVGL half of the skin and render engines cannot run here, so this file
 * defines it: the fakes below record each call in one event log, next to the
 * hooks, which is what the ordering tests compare against. skin_catalog is the
 * real one, reading and writing a throwaway skins root under the working
 * directory (ctest runs from the build tree), recreated for every test.
 */

#include "dash_app.h"
#include "skin_catalog.h"
#include "skin_parser.h"
#include "unity.h"
#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef _WIN32
#include <direct.h>
#define make_dir(p) _mkdir(p)
#else
#define make_dir(p) mkdir((p), 0755)
#endif

#define ROOT "dash_app_fixture"
#define ACTIVE_PATH ROOT "/" SKIN_CATALOG_ACTIVE_FILE

/* ── Event log ──────────────────────────────────────────────────────────── */

static char s_log[512];

static void record(const char *fmt, ...) {
	char entry[64];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(entry, sizeof(entry), fmt, ap);
	va_end(ap);
	if (s_log[0] != '\0') {
		strncat(s_log, ",", sizeof(s_log) - strlen(s_log) - 1);
	}
	strncat(s_log, entry, sizeof(s_log) - strlen(s_log) - 1);
}

/* ── Fake skin and render engines ───────────────────────────────────────── */

static esp_err_t s_stage_err;
static skin_switch_result_t s_commit_result;
static int s_discards;

/* Per-directory results, checked before s_stage_err. */
#define MAX_STAGE_RESULTS 4
static struct {
	char dir[128];
	esp_err_t err;
} s_stage_results[MAX_STAGE_RESULTS];
static int s_stage_result_count;

static void stage_result_for(const char *name, esp_err_t err) {
	TEST_ASSERT_LESS_THAN_INT(MAX_STAGE_RESULTS, s_stage_result_count);
	snprintf(s_stage_results[s_stage_result_count].dir, sizeof(s_stage_results[0].dir), ROOT "/%s", name);
	s_stage_results[s_stage_result_count++].err = err;
}

esp_err_t skin_engine_stage(const char *skin_dir, skin_staged_t *out) {
	record("stage:%s", skin_dir);
	memset(out, 0, sizeof(*out));
	for (int i = 0; i < s_stage_result_count; i++) {
		if (strcmp(s_stage_results[i].dir, skin_dir) == 0) {
			return s_stage_results[i].err;
		}
	}
	if (s_stage_err != ESP_OK) {
		return s_stage_err;
	}
	snprintf(out->dir, sizeof(out->dir), "%s", skin_dir);
	return ESP_OK;
}

void skin_staged_discard(skin_staged_t *staged) {
	(void)staged;
	s_discards++;
}

bool skin_engine_is_current(const skin_engine_t *engine, const char *skin_dir) {
	record("is_current");
	return !engine->fallback_active && strcmp(engine->skin_dir, skin_dir) == 0;
}

skin_switch_result_t skin_engine_commit(skin_engine_t *engine, skin_staged_t *staged, bool force) {
	record("commit%s", force ? ":force" : "");
	if (s_commit_result == SKIN_SWITCH_OK) {
		snprintf(engine->skin_dir, sizeof(engine->skin_dir), "%s", staged->dir);
	}
	return s_commit_result;
}

const char *skin_switch_result_str(skin_switch_result_t result) {
	(void)result;
	return "result";
}

void skin_engine_show_page(skin_engine_t *engine, uint8_t page_index) {
	record("show:%u", page_index);
	engine->active_page = page_index;
}

int render_engine_refresh_all(render_engine_t *engine) {
	(void)engine;
	record("refresh");
	return 0;
}

static esp_err_t s_load_err;
static esp_err_t s_build_err;
static char s_error_msg[256];
static int s_desc_sentinel; /* only its address matters: stands for a parsed skin_desc_t */

esp_err_t skin_engine_load_staged_assets(skin_engine_t *engine, skin_staged_t *staged) {
	record("load:%s", staged->dir);
	staged->desc = NULL;
	snprintf(engine->skin_dir, sizeof(engine->skin_dir), "%s", staged->dir);
	if (s_load_err != ESP_OK) {
		return s_load_err;
	}
	engine->desc = (skin_desc_t *)&s_desc_sentinel;
	return ESP_OK;
}

esp_err_t skin_engine_build_ui(skin_engine_t *engine) {
	record("build");
	engine->desc = NULL;
	if (s_build_err != ESP_OK) {
		return s_build_err;
	}
	engine->loaded = true;
	return ESP_OK;
}

void skin_engine_show_error(skin_engine_t *engine, const char *msg) {
	record("error");
	snprintf(s_error_msg, sizeof(s_error_msg), "%s", msg);
	engine->fallback_active = true;
}

/* ── Hooks ──────────────────────────────────────────────────────────────── */

static int s_hook_user; /* only its address matters */

static void hook_set_backlight(void *user, bool on) {
	TEST_ASSERT_EQUAL_PTR(&s_hook_user, user);
	record("backlight:%s", on ? "on" : "off");
}

static void hook_reboot(void *user) {
	TEST_ASSERT_EQUAL_PTR(&s_hook_user, user);
	record("reboot");
}

static void hook_send_device_info(void *user) {
	TEST_ASSERT_EQUAL_PTR(&s_hook_user, user);
	record("send_device_info");
}

static void hook_send_device_cert(void *user) {
	TEST_ASSERT_EQUAL_PTR(&s_hook_user, user);
	record("send_device_cert");
}

static void hook_enter_update(void *user, uint32_t baud) {
	TEST_ASSERT_EQUAL_PTR(&s_hook_user, user);
	record("enter_update:%lu", (unsigned long)baud);
}

static void hook_before_commit(void *user) {
	TEST_ASSERT_EQUAL_PTR(&s_hook_user, user);
	record("before");
}

static void hook_after_commit(void *user, skin_switch_result_t result) {
	TEST_ASSERT_EQUAL_PTR(&s_hook_user, user);
	record("after:%d", (int)result);
}

static const dash_app_hooks_t k_hooks = {
	.set_backlight = hook_set_backlight,
	.reboot = hook_reboot,
	.send_device_info = hook_send_device_info,
	.send_device_cert = hook_send_device_cert,
	.enter_update = hook_enter_update,
	.before_commit = hook_before_commit,
	.after_commit = hook_after_commit,
	.user = &s_hook_user,
};

/* ── Fixture ────────────────────────────────────────────────────────────── */

static skin_engine_t s_skin;
static render_engine_t s_render;
static dash_app_t s_app;

static bool file_exists(const char *path) {
	struct stat st;
	return stat(path, &st) == 0;
}

/** The name in .active, or "" if there is none. */
static const char *active_name(void) {
	static char buf[64];
	buf[0] = '\0';
	FILE *f = fopen(ACTIVE_PATH, "r");
	if (f) {
		if (fgets(buf, sizeof(buf), f)) {
			buf[strcspn(buf, "\r\n")] = '\0';
		}
		fclose(f);
	}
	return buf;
}

static void write_active(const char *name) {
	FILE *f = fopen(ACTIVE_PATH, "w");
	TEST_ASSERT_NOT_NULL(f);
	fprintf(f, "%s\n", name);
	fclose(f);
}

/** A skin the catalog accepts: a directory holding a skin.json. The file is
 *  empty because load_assets is faked and the catalog only checks it exists. */
static void make_skin(const char *name) {
	char path[128];
	snprintf(path, sizeof(path), ROOT "/%s", name);
	make_dir(path);
	snprintf(path, sizeof(path), ROOT "/%s/skin.json", name);
	FILE *f = fopen(path, "w");
	TEST_ASSERT_NOT_NULL(f);
	fclose(f);
}

/** Delete @p path and everything under it; no-op if it is not there. */
static void remove_tree(const char *path) {
	DIR *dir = opendir(path);
	if (dir) {
		struct dirent *entry;
		while ((entry = readdir(dir)) != NULL) {
			if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
				continue;
			}
			char child[512];
			snprintf(child, sizeof(child), "%s/%s", path, entry->d_name);
			remove_tree(child);
		}
		closedir(dir);
		rmdir(path);
	} else {
		unlink(path);
	}
}

static void remove_root(void) { remove_tree(ROOT); }

void setUp(void) {
	remove_root();
	make_dir(ROOT);

	s_log[0] = '\0';
	s_stage_err = ESP_OK;
	s_stage_result_count = 0;
	s_commit_result = SKIN_SWITCH_OK;
	s_discards = 0;
	s_load_err = ESP_OK;
	s_build_err = ESP_OK;
	s_error_msg[0] = '\0';

	memset(&s_skin, 0, sizeof(s_skin));
	memset(&s_render, 0, sizeof(s_render));
	snprintf(s_skin.skin_dir, sizeof(s_skin.skin_dir), ROOT "/current");
	s_skin.page_count = 3;
	s_skin.loaded = true;
	dash_app_init(&s_app, &s_skin, &s_render, ROOT, &k_hooks);
}

void tearDown(void) { remove_root(); }

/* ── Command builders ───────────────────────────────────────────────────── */

static void dispatch(uint8_t command, uint8_t arg_len, const uint8_t *args) {
	telemetry_command_t cmd = {.command = command, .seq = 7, .arg_len = arg_len};
	if (arg_len) {
		memcpy(cmd.args, args, arg_len);
	}
	dash_app_dispatch(&s_app, &cmd);
}

static void dispatch_u8(uint8_t command, uint8_t arg) { dispatch(command, 1, &arg); }

static void dispatch_set_skin(const char *name) {
	dispatch(SYS_CMD_SET_SKIN, (uint8_t)strlen(name), (const uint8_t *)name);
}

/* ── Boot ───────────────────────────────────────────────────────────────── */

/* A zeroed engine, as skin_engine_init() leaves it: no skin_dir, nothing loaded. */
static void boot_setup(const char *skins_root, const dash_app_hooks_t *hooks) {
	memset(&s_skin, 0, sizeof(s_skin));
	dash_app_init(&s_app, &s_skin, &s_render, skins_root, hooks);
}

static dash_app_boot_opts_t boot_opts(void) {
	return (dash_app_boot_opts_t){.storage_ok = true, .default_skin = "default"};
}

static void test_boot_from_active(void) {
	make_skin("a");
	make_skin("default");
	make_skin("zeta");
	write_active("zeta");
	boot_setup(ROOT, NULL);
	dash_app_boot_opts_t opts = boot_opts();
	TEST_ASSERT_EQUAL_INT(ESP_OK, dash_app_boot_prepare(&s_app, &opts));
	dash_app_boot_finish(&s_app);
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/zeta,load:" ROOT "/zeta,build", s_log);
	TEST_ASSERT_EQUAL_STRING(ROOT "/zeta", s_skin.skin_dir);
	TEST_ASSERT_TRUE(s_skin.loaded);
	TEST_ASSERT_EQUAL_STRING("", s_app.boot_error);
}

static void test_boot_from_default_without_active(void) {
	make_skin("a");
	make_skin("default");
	boot_setup(ROOT, NULL);
	dash_app_boot_opts_t opts = boot_opts();
	dash_app_boot_prepare(&s_app, &opts);
	dash_app_boot_finish(&s_app);
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/default,load:" ROOT "/default,build", s_log);
}

static void test_boot_from_default_when_active_names_a_missing_skin(void) {
	make_skin("default");
	write_active("gone");
	boot_setup(ROOT, NULL);
	dash_app_boot_opts_t opts = boot_opts();
	dash_app_boot_prepare(&s_app, &opts);
	dash_app_boot_finish(&s_app);
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/default,load:" ROOT "/default,build", s_log);
}

static void test_boot_from_first_skin_alphabetically(void) {
	make_skin("zeta");
	make_skin("beta");
	make_skin("mid");
	boot_setup(ROOT, NULL);
	dash_app_boot_opts_t opts = boot_opts();
	dash_app_boot_prepare(&s_app, &opts);
	dash_app_boot_finish(&s_app);
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/beta,load:" ROOT "/beta,build", s_log);
}

static void test_boot_without_default_uses_first_skin(void) {
	make_skin("beta");
	boot_setup(ROOT, NULL);
	dash_app_boot_opts_t opts = {.storage_ok = true};
	dash_app_boot_prepare(&s_app, &opts);
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/beta,load:" ROOT "/beta", s_log);
}

static void test_boot_explicit_dir_ignores_active(void) {
	make_skin("a");
	make_skin("other");
	write_active("a");
	boot_setup(ROOT, NULL);
	dash_app_boot_opts_t opts = {.storage_ok = true, .default_skin = "a", .explicit_dir = ROOT "/other"};
	TEST_ASSERT_EQUAL_INT(ESP_OK, dash_app_boot_prepare(&s_app, &opts));
	dash_app_boot_finish(&s_app);
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/other,load:" ROOT "/other,build", s_log);
	TEST_ASSERT_EQUAL_STRING("other", s_app.boot_name);
}

static void test_boot_explicit_dir_is_not_checked_against_the_catalog(void) {
	boot_setup(ROOT, NULL); /* no skins on disk at all: load_assets decides */
	dash_app_boot_opts_t opts = {.storage_ok = true, .explicit_dir = "elsewhere\\mine\\"};
	TEST_ASSERT_EQUAL_INT(ESP_OK, dash_app_boot_prepare(&s_app, &opts));
	TEST_ASSERT_EQUAL_STRING("stage:elsewhere\\mine\\,load:elsewhere\\mine\\", s_log);
	TEST_ASSERT_EQUAL_STRING("mine", s_app.boot_name);
}

static void test_boot_prepare_loads_and_only_finish_builds(void) {
	make_skin("a");
	boot_setup(ROOT, NULL);
	dash_app_boot_opts_t opts = boot_opts();
	dash_app_boot_prepare(&s_app, &opts);
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/a,load:" ROOT "/a", s_log);
	TEST_ASSERT_FALSE(s_skin.loaded);
	dash_app_boot_finish(&s_app);
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/a,load:" ROOT "/a,build", s_log);
	TEST_ASSERT_TRUE(s_skin.loaded);
}

static void test_boot_without_storage_reads_nothing(void) {
	make_skin("a");
	boot_setup(ROOT, NULL);
	dash_app_boot_opts_t opts = {.storage_ok = false, .default_skin = "a"};
	TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_STATE, dash_app_boot_prepare(&s_app, &opts));
	dash_app_boot_finish(&s_app);
	TEST_ASSERT_EQUAL_STRING("error", s_log);
	TEST_ASSERT_EQUAL_STRING("No SD card", s_error_msg);
	TEST_ASSERT_EQUAL_STRING("", s_skin.skin_dir);
}

static void test_boot_no_skin_found(void) {
	boot_setup(ROOT, NULL);
	dash_app_boot_opts_t opts = boot_opts();
	TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, dash_app_boot_prepare(&s_app, &opts));
	dash_app_boot_finish(&s_app);
	TEST_ASSERT_EQUAL_STRING("error", s_log);
	TEST_ASSERT_EQUAL_STRING("No skin found under\n" ROOT, s_error_msg);
	TEST_ASSERT_EQUAL_STRING("", s_skin.skin_dir);
}

static void test_boot_explicit_dir_too_long(void) {
	char dir[SKIN_DIR_MAX + 1];
	memset(dir, 'x', SKIN_DIR_MAX);
	dir[SKIN_DIR_MAX] = '\0';
	boot_setup(ROOT, NULL);
	dash_app_boot_opts_t opts = {.storage_ok = true, .explicit_dir = dir};
	TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_SIZE, dash_app_boot_prepare(&s_app, &opts));
	dash_app_boot_finish(&s_app);
	TEST_ASSERT_EQUAL_STRING("error", s_log);
	char expected[SKIN_DIR_MAX + 32];
	snprintf(expected, sizeof(expected), "Skin path too long:\n%s", dir);
	TEST_ASSERT_EQUAL_STRING(expected, s_error_msg);
	TEST_ASSERT_EQUAL_STRING("", s_skin.skin_dir);
}

/* One char shorter than the limit still fits. */
static void test_boot_explicit_dir_at_the_limit_fits(void) {
	char dir[SKIN_DIR_MAX];
	memset(dir, 'x', SKIN_DIR_MAX - 1);
	dir[SKIN_DIR_MAX - 1] = '\0';
	boot_setup(ROOT, NULL);
	dash_app_boot_opts_t opts = {.storage_ok = true, .explicit_dir = dir};
	TEST_ASSERT_EQUAL_INT(ESP_OK, dash_app_boot_prepare(&s_app, &opts));
	TEST_ASSERT_EQUAL_STRING(dir, s_skin.skin_dir);
}

/* The catalog reads paths up to 256 bytes, the engine only SKIN_DIR_MAX: a
 * root in between finds its skin and then cannot hand the path over. */
static void test_boot_catalog_path_too_long(void) {
	static char root[256];
	snprintf(root, sizeof(root), ROOT);
	const int widths[] = {50, 50, 7};
	for (size_t i = 0; i < sizeof(widths) / sizeof(widths[0]); i++) {
		size_t len = strlen(root);
		root[len] = '/';
		memset(root + len + 1, 'd', widths[i]);
		root[len + 1 + widths[i]] = '\0';
		make_dir(root);
	}
	TEST_ASSERT_GREATER_OR_EQUAL(SKIN_DIR_MAX - 2, (int)strlen(root));
	char path[300];
	snprintf(path, sizeof(path), "%s/a", root);
	make_dir(path);
	snprintf(path, sizeof(path), "%s/a/skin.json", root);
	FILE *f = fopen(path, "w");
	TEST_ASSERT_NOT_NULL(f);
	fclose(f);

	boot_setup(root, NULL);
	dash_app_boot_opts_t opts = {.storage_ok = true};
	TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_SIZE, dash_app_boot_prepare(&s_app, &opts));
	dash_app_boot_finish(&s_app);
	TEST_ASSERT_EQUAL_STRING("error", s_log);
	TEST_ASSERT_EQUAL_STRING("Skin path too long:\na", s_error_msg);
	TEST_ASSERT_EQUAL_STRING("", s_skin.skin_dir);
}

static void test_boot_assets_fail(void) {
	make_skin("a");
	s_load_err = ESP_ERR_NOT_FOUND;
	boot_setup(ROOT, NULL);
	dash_app_boot_opts_t opts = boot_opts();
	TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, dash_app_boot_prepare(&s_app, &opts));
	dash_app_boot_finish(&s_app);
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/a,load:" ROOT "/a,error", s_log);
	TEST_ASSERT_EQUAL_STRING("Skin 'a' failed to load\n(missing file)", s_error_msg);
	TEST_ASSERT_EQUAL_STRING(ROOT "/a", s_skin.skin_dir);
	TEST_ASSERT_FALSE(s_skin.loaded);
}

/* skin.json is staged before any asset is read, so its failure says so rather
 * than borrowing an asset's reason. */
static void test_boot_skin_json_missing(void) {
	make_skin("a");
	s_stage_err = ESP_ERR_NOT_FOUND;
	boot_setup(ROOT, NULL);
	dash_app_boot_opts_t opts = boot_opts();
	TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, dash_app_boot_prepare(&s_app, &opts));
	dash_app_boot_finish(&s_app);
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/a,error", s_log);
	TEST_ASSERT_EQUAL_STRING("Skin 'a' failed to load\n(missing skin.json)", s_error_msg);
	TEST_ASSERT_EQUAL_STRING(ROOT "/a", s_skin.skin_dir);
}

static void test_boot_skin_json_invalid(void) {
	make_skin("a");
	s_stage_err = ESP_FAIL;
	boot_setup(ROOT, NULL);
	dash_app_boot_opts_t opts = boot_opts();
	TEST_ASSERT_EQUAL_INT(ESP_FAIL, dash_app_boot_prepare(&s_app, &opts));
	dash_app_boot_finish(&s_app);
	TEST_ASSERT_EQUAL_STRING("Skin 'a' failed to load\n(invalid skin.json)", s_error_msg);
}

/* skin_dir is boot's own: whatever the engine held before, an early exit
 * leaves nothing for RELOAD_SKIN to retry. */
static void test_boot_no_skin_clears_a_stale_skin_dir(void) {
	boot_setup(ROOT, NULL);
	snprintf(s_skin.skin_dir, sizeof(s_skin.skin_dir), "stale");
	dash_app_boot_opts_t opts = boot_opts();
	dash_app_boot_prepare(&s_app, &opts);
	TEST_ASSERT_EQUAL_STRING("", s_skin.skin_dir);
}

static void test_boot_build_fails(void) {
	make_skin("a");
	s_build_err = ESP_FAIL;
	boot_setup(ROOT, NULL);
	dash_app_boot_opts_t opts = boot_opts();
	TEST_ASSERT_EQUAL_INT(ESP_OK, dash_app_boot_prepare(&s_app, &opts));
	dash_app_boot_finish(&s_app);
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/a,load:" ROOT "/a,build,error", s_log);
	TEST_ASSERT_EQUAL_STRING("Skin 'a' failed to build", s_error_msg);
	TEST_ASSERT_EQUAL_STRING(ROOT "/a", s_skin.skin_dir);
}

static void test_boot_successful_run_shows_no_error(void) {
	make_skin("a");
	boot_setup(ROOT, NULL);
	dash_app_boot_opts_t opts = boot_opts();
	dash_app_boot_prepare(&s_app, &opts);
	dash_app_boot_finish(&s_app);
	TEST_ASSERT_EQUAL_STRING("", s_error_msg);
	TEST_ASSERT_FALSE(s_skin.fallback_active);
}

static void test_boot_prepare_clears_the_previous_failure(void) {
	boot_setup(ROOT, NULL);
	dash_app_boot_opts_t opts = boot_opts();
	dash_app_boot_prepare(&s_app, &opts);
	TEST_ASSERT_NOT_EQUAL('\0', s_app.boot_error[0]);
	make_skin("a");
	dash_app_boot_prepare(&s_app, &opts);
	TEST_ASSERT_EQUAL_STRING("", s_app.boot_error);
}

/* The point of seeding skin_dir: fix the file, send RELOAD_SKIN, and the boot
 * skin comes back from the error screen. */
static void test_boot_reload_after_asset_failure_retries_the_boot_skin(void) {
	make_skin("a");
	s_load_err = ESP_ERR_NOT_FOUND;
	boot_setup(ROOT, &k_hooks);
	dash_app_boot_opts_t opts = boot_opts();
	dash_app_boot_prepare(&s_app, &opts);
	dash_app_boot_finish(&s_app);

	s_log[0] = '\0';
	dispatch(SYS_CMD_RELOAD_SKIN, 0, NULL);
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/a,before,commit:force,refresh,after:0", s_log);
}

/* The common case: a typo in skin.json, fixed on disk, then F5. */
static void test_boot_reload_after_skin_json_failure_retries_the_boot_skin(void) {
	make_skin("a");
	s_stage_err = ESP_FAIL;
	boot_setup(ROOT, &k_hooks);
	dash_app_boot_opts_t opts = boot_opts();
	dash_app_boot_prepare(&s_app, &opts);
	dash_app_boot_finish(&s_app);

	s_stage_err = ESP_OK; /* the file is fixed */
	s_log[0] = '\0';
	dispatch(SYS_CMD_RELOAD_SKIN, 0, NULL);
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/a,before,commit:force,refresh,after:0", s_log);
}

/* ── init ───────────────────────────────────────────────────────────────── */

static void test_init_backlight_starts_on_and_hooks_are_copied(void) {
	TEST_ASSERT_TRUE(s_app.backlight_on);
	TEST_ASSERT_EQUAL_PTR(hook_reboot, s_app.hooks.reboot);
	TEST_ASSERT_EQUAL_STRING(ROOT, s_app.skins_root);
}

static void test_init_without_hooks_leaves_them_null(void) {
	dash_app_init(&s_app, &s_skin, &s_render, ROOT, NULL);
	TEST_ASSERT_NULL(s_app.hooks.set_backlight);
	TEST_ASSERT_NULL(s_app.hooks.reboot);
	TEST_ASSERT_NULL(s_app.hooks.before_commit);
	TEST_ASSERT_NULL(s_app.hooks.after_commit);
}

/* ── NOP, unknown, malformed ────────────────────────────────────────────── */

static void test_nop_does_nothing(void) {
	dispatch(SYS_CMD_NOP, 0, NULL);
	TEST_ASSERT_EQUAL_STRING("", s_log);
}

static void test_unknown_opcode_is_ignored(void) {
	uint8_t args[] = {1, 2, 3};
	dispatch(0x42, sizeof(args), args);
	TEST_ASSERT_EQUAL_STRING("", s_log);
}

static void test_too_short_frames_are_dropped(void) {
	static const uint8_t needs_arg[] = {
		SYS_CMD_SET_SCREEN, SYS_CMD_CYCLE_SCREEN, SYS_CMD_SET_SKIN, SYS_CMD_SET_BACKLIGHT, SYS_CMD_DEBUG_OVERLAY,
	};
	for (size_t i = 0; i < sizeof(needs_arg); i++) {
		dispatch(needs_arg[i], 0, NULL);
	}
	TEST_ASSERT_EQUAL_STRING("", s_log);
	TEST_ASSERT_TRUE_MESSAGE(s_app.backlight_on, "a malformed SET_BACKLIGHT must not change the state");
	TEST_ASSERT_FALSE(file_exists(ACTIVE_PATH));
}

/* ── SET_SCREEN / CYCLE_SCREEN ──────────────────────────────────────────── */

static void test_set_screen_in_range(void) {
	dispatch_u8(SYS_CMD_SET_SCREEN, 2);
	TEST_ASSERT_EQUAL_STRING("show:2", s_log);
}

static void test_set_screen_out_of_range_is_ignored(void) {
	dispatch_u8(SYS_CMD_SET_SCREEN, 3);
	TEST_ASSERT_EQUAL_STRING("", s_log);
}

static void test_cycle_screen_forward_wraps(void) {
	s_skin.active_page = 2;
	dispatch_u8(SYS_CMD_CYCLE_SCREEN, 1);
	TEST_ASSERT_EQUAL_STRING("show:0", s_log);
}

static void test_cycle_screen_backward_wraps(void) {
	s_skin.active_page = 0;
	dispatch_u8(SYS_CMD_CYCLE_SCREEN, (uint8_t)-1);
	TEST_ASSERT_EQUAL_STRING("show:2", s_log);
}

static void test_cycle_screen_delta_larger_than_count(void) {
	s_skin.active_page = 1;
	dispatch_u8(SYS_CMD_CYCLE_SCREEN, (uint8_t)-5); /* (1 - 5) mod 3 = 2 */
	dispatch_u8(SYS_CMD_CYCLE_SCREEN, 7);			 /* (2 + 7) mod 3 = 0 */
	TEST_ASSERT_EQUAL_STRING("show:2,show:0", s_log);
}

static void test_cycle_screen_without_screens_is_ignored(void) {
	s_skin.page_count = 0;
	dispatch_u8(SYS_CMD_CYCLE_SCREEN, 1);
	TEST_ASSERT_EQUAL_STRING("", s_log);
}

/* ── SET_SKIN ───────────────────────────────────────────────────────────── */

static void test_set_skin_runs_the_whole_sequence_in_order(void) {
	dispatch_set_skin("next");
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/next,is_current,before,commit,refresh,after:0", s_log);
	TEST_ASSERT_EQUAL_STRING("next", active_name());
}

static void test_set_skin_nul_padded_name(void) {
	uint8_t args[8] = {'n', 'e', 'x', 't'}; /* rest NUL, as the wire pads it */
	dispatch(SYS_CMD_SET_SKIN, sizeof(args), args);
	TEST_ASSERT_EQUAL_STRING("next", active_name());
}

static void test_set_skin_to_current_skin_touches_nothing(void) {
	write_active("current");
	dispatch_set_skin("current");
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/current,is_current", s_log);
	TEST_ASSERT_EQUAL_INT(1, s_discards);
	TEST_ASSERT_EQUAL_STRING("current", active_name());
}

static void test_set_skin_to_current_skin_retries_from_error_screen(void) {
	s_skin.fallback_active = true;
	dispatch_set_skin("current");
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/current,is_current,before,commit,refresh,after:0", s_log);
}

/* SET_SKIN's fallback needs the default that boot_prepare() copies. Boot with
 * no storage so it reads nothing, then put back the skin the fixture runs. */
static void set_default_skin(const char *name) {
	const dash_app_boot_opts_t opts = {.storage_ok = false, .default_skin = name};
	dash_app_boot_prepare(&s_app, &opts);
	snprintf(s_skin.skin_dir, sizeof(s_skin.skin_dir), ROOT "/current");
	s_log[0] = '\0';
}

static void test_set_skin_rejected_at_stage_calls_no_hook(void) {
	/* The requested skin and the default are both missing: nothing changes. */
	set_default_skin("default");
	stage_result_for("missing", ESP_ERR_NOT_FOUND);
	stage_result_for("default", ESP_ERR_NOT_FOUND);
	dispatch_set_skin("missing");
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/missing,stage:" ROOT "/default", s_log);
	TEST_ASSERT_FALSE(file_exists(ACTIVE_PATH));
}

static void test_set_skin_missing_falls_back_to_the_default(void) {
	set_default_skin("default");
	stage_result_for("ghost", ESP_ERR_NOT_FOUND);
	dispatch_set_skin("ghost");
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/ghost,stage:" ROOT "/default,is_current,before,commit,refresh,after:0",
							 s_log);
	TEST_ASSERT_EQUAL_STRING("default", active_name());
}

static void test_set_skin_existing_skin_writes_active_once_and_stages_once(void) {
	set_default_skin("default");
	dispatch_set_skin("next");
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/next,is_current,before,commit,refresh,after:0", s_log);
	TEST_ASSERT_EQUAL_STRING("next", active_name());
}

static void test_set_skin_missing_with_an_empty_default_stages_once(void) {
	dash_app_init(&s_app, &s_skin, &s_render, ROOT, NULL);
	set_default_skin("");
	write_active("current");
	stage_result_for("ghost", ESP_ERR_NOT_FOUND);
	dispatch_set_skin("ghost");
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/ghost", s_log);
	TEST_ASSERT_EQUAL_STRING("current", active_name());
}

static void test_set_skin_missing_default_with_no_hooks_keeps_the_skin(void) {
	dash_app_init(&s_app, &s_skin, &s_render, ROOT, NULL);
	set_default_skin("default");
	write_active("current");
	stage_result_for("ghost", ESP_ERR_NOT_FOUND);
	stage_result_for("default", ESP_ERR_NOT_FOUND);
	dispatch_set_skin("ghost");
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/ghost,stage:" ROOT "/default", s_log);
	TEST_ASSERT_EQUAL_STRING("current", active_name());
}

static void test_set_skin_missing_name_equal_to_the_default_stages_once(void) {
	set_default_skin("ghost");
	stage_result_for("ghost", ESP_ERR_NOT_FOUND);
	dispatch_set_skin("ghost");
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/ghost", s_log);
	TEST_ASSERT_FALSE(file_exists(ACTIVE_PATH));
}

static void test_set_skin_fallback_to_the_current_default_does_not_commit(void) {
	set_default_skin("default");
	snprintf(s_skin.skin_dir, sizeof(s_skin.skin_dir), ROOT "/default");
	write_active("default");
	stage_result_for("ghost", ESP_ERR_NOT_FOUND);
	dispatch_set_skin("ghost");
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/ghost,stage:" ROOT "/default,is_current", s_log);
	TEST_ASSERT_EQUAL_INT(1, s_discards);
	TEST_ASSERT_EQUAL_STRING("default", active_name());
}

static void test_set_skin_broken_skin_is_rejected_without_fallback(void) {
	set_default_skin("default");
	stage_result_for("broken", ESP_FAIL);
	dispatch_set_skin("broken");
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/broken", s_log);
	TEST_ASSERT_FALSE(file_exists(ACTIVE_PATH));
}

static void test_set_skin_invalid_name_is_never_staged(void) {
	dispatch_set_skin("../etc");
	dispatch_set_skin("a/b");
	TEST_ASSERT_EQUAL_STRING("", s_log);
	TEST_ASSERT_FALSE(file_exists(ACTIVE_PATH));
}

static void test_set_skin_rolled_back_is_not_persisted(void) {
	write_active("current");
	s_commit_result = SKIN_SWITCH_ROLLED_BACK;
	dispatch_set_skin("broken");
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/broken,is_current,before,commit,refresh,after:3", s_log);
	TEST_ASSERT_EQUAL_STRING("current", active_name());
}

static void test_set_skin_failed_is_not_persisted(void) {
	s_commit_result = SKIN_SWITCH_FAILED;
	dispatch_set_skin("broken");
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/broken,is_current,before,commit,refresh,after:4", s_log);
	TEST_ASSERT_FALSE(file_exists(ACTIVE_PATH));
}

static void test_set_skin_without_hooks(void) {
	dash_app_init(&s_app, &s_skin, &s_render, ROOT, NULL);
	dispatch_set_skin("next");
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/next,is_current,commit,refresh", s_log);
	TEST_ASSERT_EQUAL_STRING("next", active_name());
}

/* ── RELOAD_SKIN ────────────────────────────────────────────────────────── */

static void test_reload_forces_commit_and_never_persists(void) {
	write_active("other");
	dispatch(SYS_CMD_RELOAD_SKIN, 0, NULL);
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/current,before,commit:force,refresh,after:0", s_log);
	TEST_ASSERT_EQUAL_STRING("other", active_name());
}

static void test_reload_without_a_skin_is_ignored(void) {
	s_skin.skin_dir[0] = '\0';
	dispatch(SYS_CMD_RELOAD_SKIN, 0, NULL);
	TEST_ASSERT_EQUAL_STRING("", s_log);
}

static void test_reload_rejected_at_stage_calls_no_hook(void) {
	s_stage_err = ESP_FAIL;
	dispatch(SYS_CMD_RELOAD_SKIN, 0, NULL);
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/current", s_log);
}

/* ── SET_BACKLIGHT ──────────────────────────────────────────────────────── */

static void test_set_backlight_off_and_on(void) {
	dispatch_u8(SYS_CMD_SET_BACKLIGHT, 0);
	TEST_ASSERT_FALSE(s_app.backlight_on);
	dispatch_u8(SYS_CMD_SET_BACKLIGHT, 100);
	TEST_ASSERT_TRUE(s_app.backlight_on);
	TEST_ASSERT_EQUAL_STRING("backlight:off,backlight:on", s_log);
}

static void test_set_backlight_partial_and_over_range_mean_on(void) {
	s_app.backlight_on = false;
	dispatch_u8(SYS_CMD_SET_BACKLIGHT, 40);
	dispatch_u8(SYS_CMD_SET_BACKLIGHT, 250);
	TEST_ASSERT_TRUE(s_app.backlight_on);
	TEST_ASSERT_EQUAL_STRING("backlight:on,backlight:on", s_log);
}

static void test_set_backlight_without_hook_still_records_state(void) {
	dash_app_init(&s_app, &s_skin, &s_render, ROOT, NULL);
	dispatch_u8(SYS_CMD_SET_BACKLIGHT, 0);
	TEST_ASSERT_FALSE(s_app.backlight_on);
	TEST_ASSERT_EQUAL_STRING("", s_log);
}

/* ── DEBUG_OVERLAY ──────────────────────────────────────────────────────── */

static void test_debug_overlay_every_mode_is_accepted(void) {
	/* render_debug.h is the no-op build here; this checks dispatch reaches
	 * every branch, including the bad mode, without touching anything else. */
	for (uint8_t mode = 0; mode <= 3; mode++) {
		dispatch_u8(SYS_CMD_DEBUG_OVERLAY, mode);
	}
	TEST_ASSERT_EQUAL_STRING("", s_log);
}

/* ── REBOOT ─────────────────────────────────────────────────────────────── */

static void test_reboot_calls_hook(void) {
	dispatch(SYS_CMD_REBOOT, 0, NULL);
	TEST_ASSERT_EQUAL_STRING("reboot", s_log);
}

static void test_reboot_without_hook_is_ignored(void) {
	dash_app_init(&s_app, &s_skin, &s_render, ROOT, NULL);
	dispatch(SYS_CMD_REBOOT, 0, NULL);
	TEST_ASSERT_EQUAL_STRING("", s_log);
}

/* ── GET_INFO (#122) ────────────────────────────────────────────────────── */

static void test_init_copies_the_send_device_info_hook(void) {
	TEST_ASSERT_EQUAL_PTR(hook_send_device_info, s_app.hooks.send_device_info);
	dash_app_init(&s_app, &s_skin, &s_render, ROOT, NULL);
	TEST_ASSERT_NULL(s_app.hooks.send_device_info);
}

static void test_get_info_calls_hook(void) {
	dispatch(SYS_CMD_GET_INFO, 0, NULL);
	TEST_ASSERT_EQUAL_STRING("send_device_info", s_log);
}

static void test_get_info_ignores_extra_args(void) {
	uint8_t args[] = {1, 2};
	dispatch(SYS_CMD_GET_INFO, sizeof(args), args);
	TEST_ASSERT_EQUAL_STRING("send_device_info", s_log);
}

/* The simulation: no hook, nothing sent, nothing else touched. */
static void test_get_info_without_hook_is_ignored(void) {
	dash_app_init(&s_app, &s_skin, &s_render, ROOT, NULL);
	dispatch(SYS_CMD_GET_INFO, 0, NULL);
	TEST_ASSERT_EQUAL_STRING("", s_log);
}

/* ── GET_CERT (#164) ────────────────────────────────────────────────────── */

static void test_init_copies_the_send_device_cert_hook(void) {
	TEST_ASSERT_EQUAL_PTR(hook_send_device_cert, s_app.hooks.send_device_cert);
	dash_app_init(&s_app, &s_skin, &s_render, ROOT, NULL);
	TEST_ASSERT_NULL(s_app.hooks.send_device_cert);
}

static void test_get_cert_calls_hook(void) {
	dispatch(SYS_CMD_GET_CERT, 0, NULL);
	TEST_ASSERT_EQUAL_STRING("send_device_cert", s_log);
}

static void test_get_cert_ignores_extra_args(void) {
	uint8_t args[] = {1, 2};
	dispatch(SYS_CMD_GET_CERT, sizeof(args), args);
	TEST_ASSERT_EQUAL_STRING("send_device_cert", s_log);
}

static void test_get_cert_without_hook_is_ignored(void) {
	dash_app_init(&s_app, &s_skin, &s_render, ROOT, NULL);
	dispatch(SYS_CMD_GET_CERT, 0, NULL);
	TEST_ASSERT_EQUAL_STRING("", s_log);
}

/* ── Identity (#164) ────────────────────────────────────────────────────── */

static void test_fill_device_info_leaves_identity_unknown(void) {
	telemetry_device_info_t info;
	memset(&info, 0xEE, sizeof info);
	dash_app_fill_device_info(&info, "1.4.0", TELEM_DEVINFO_LAYOUT_AB_OTA_KEYS, 0, 0);

	const uint8_t no_mac[TELEM_DEVINFO_MAC_LEN] = {0};
	TEST_ASSERT_EQUAL_UINT8(TELEM_LICENSE_UNKNOWN, info.license_state);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(no_mac, info.mac, sizeof no_mac);
}

static void test_license_state_table(void) {
	static const struct {
		cert_store_status_t store;
		license_result_t check;
		uint8_t state;
	} k_rows[] = {
		{CERT_STORE_OK, LICENSE_VALID, TELEM_LICENSE_VALID},
		{CERT_STORE_OK, LICENSE_BAD_LENGTH, TELEM_LICENSE_BAD_LENGTH},
		{CERT_STORE_OK, LICENSE_UNKNOWN_VERSION, TELEM_LICENSE_UNKNOWN_VERSION},
		{CERT_STORE_OK, LICENSE_UNKNOWN_KEY, TELEM_LICENSE_UNKNOWN_KEY},
		{CERT_STORE_OK, LICENSE_BAD_SIGNATURE, TELEM_LICENSE_BAD_SIGNATURE},
		{CERT_STORE_OK, LICENSE_WRONG_DEVICE, TELEM_LICENSE_WRONG_DEVICE},
		{CERT_STORE_OK, LICENSE_VERIFY_ERROR, TELEM_LICENSE_VERIFY_ERROR},
		{CERT_STORE_OK, LICENSE_INVALID_ARG, TELEM_LICENSE_VERIFY_ERROR},
		{CERT_STORE_OK, (license_result_t)99, TELEM_LICENSE_VERIFY_ERROR},
		/* A load that failed decides alone, whatever the check says. */
		{CERT_STORE_EMPTY, LICENSE_VALID, TELEM_LICENSE_MISSING},
		{CERT_STORE_BAD_SIZE, LICENSE_VALID, TELEM_LICENSE_BAD_LENGTH},
		{CERT_STORE_UNAVAILABLE, LICENSE_VALID, TELEM_LICENSE_STORAGE_ERROR},
		{(cert_store_status_t)99, LICENSE_VALID, TELEM_LICENSE_VERIFY_ERROR},
	};
	for (size_t i = 0; i < sizeof k_rows / sizeof k_rows[0]; i++) {
		TEST_ASSERT_EQUAL_UINT8(k_rows[i].state, dash_app_license_state(k_rows[i].store, k_rows[i].check));
	}
}

static void test_license_state_names(void) {
	static const char *const k_names[] = {
		"unknown",		"valid",		"missing",		"bad_length",	 "unknown_version",
		"unknown_key", "bad_signature", "wrong_device", "verify_error", "storage_error",
		"unknown",
	};
	for (size_t i = 0; i < sizeof k_names / sizeof k_names[0]; i++) {
		TEST_ASSERT_EQUAL_STRING(k_names[i], dash_app_license_state_name((uint8_t)i));
	}
}

/* ── DEVICE_CERT (#164) ─────────────────────────────────────────────────── */

static void fill_pattern(uint8_t *cert, size_t len) {
	for (size_t i = 0; i < len; i++) {
		cert[i] = (uint8_t)i;
	}
}

static void test_device_cert_splits_108_bytes_in_two(void) {
	uint8_t cert[CERT_STORE_SIZE];
	fill_pattern(cert, sizeof cert);
	telemetry_device_cert_t out;

	TEST_ASSERT_EQUAL_UINT8(2, dash_app_device_cert_frames(sizeof cert));

	memset(&out, 0xEE, sizeof out);
	TEST_ASSERT_EQUAL_size_t(64, dash_app_fill_device_cert(&out, cert, sizeof cert, 0));
	TEST_ASSERT_EQUAL_UINT8(0, out.part);
	TEST_ASSERT_EQUAL_UINT8(2, out.parts);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(cert, out.data, 62);

	memset(&out, 0xEE, sizeof out);
	TEST_ASSERT_EQUAL_size_t(48, dash_app_fill_device_cert(&out, cert, sizeof cert, 1));
	TEST_ASSERT_EQUAL_UINT8(1, out.part);
	TEST_ASSERT_EQUAL_UINT8(2, out.parts);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(&cert[62], out.data, 46);
	TEST_ASSERT_EACH_EQUAL_HEX8(0, &out.data[46], sizeof out.data - 46);

	TEST_ASSERT_EQUAL_size_t(0, dash_app_fill_device_cert(&out, cert, sizeof cert, 2));
}

static void test_device_cert_empty_answer(void) {
	uint8_t cert[CERT_STORE_SIZE];
	fill_pattern(cert, sizeof cert);
	const struct {
		const uint8_t *cert;
		size_t len;
	} k_empty[] = {{NULL, 0}, {cert, 0}, {NULL, sizeof cert}};

	TEST_ASSERT_EQUAL_UINT8(1, dash_app_device_cert_frames(0));
	for (size_t i = 0; i < sizeof k_empty / sizeof k_empty[0]; i++) {
		telemetry_device_cert_t out;
		memset(&out, 0xEE, sizeof out);
		TEST_ASSERT_EQUAL_size_t(2, dash_app_fill_device_cert(&out, k_empty[i].cert, k_empty[i].len, 0));
		TEST_ASSERT_EQUAL_UINT8(0, out.part);
		TEST_ASSERT_EQUAL_UINT8(0, out.parts);
		TEST_ASSERT_EACH_EQUAL_HEX8(0, out.data, sizeof out.data);
	}
}

static void test_device_cert_frame_count(void) {
	TEST_ASSERT_EQUAL_UINT8(1, dash_app_device_cert_frames(62));
	TEST_ASSERT_EQUAL_UINT8(2, dash_app_device_cert_frames(63));
	TEST_ASSERT_EQUAL_UINT8(255, dash_app_device_cert_frames(255 * 62));
	TEST_ASSERT_EQUAL_UINT8(1, dash_app_device_cert_frames(255 * 62 + 1));
}

/* ── ENTER_UPDATE (#124) ────────────────────────────────────────────────── */

static void test_init_copies_the_enter_update_hook(void) {
	TEST_ASSERT_EQUAL_PTR(hook_enter_update, s_app.hooks.enter_update);
	dash_app_init(&s_app, &s_skin, &s_render, ROOT, NULL);
	TEST_ASSERT_NULL(s_app.hooks.enter_update);
}

static void test_enter_update_calls_hook_once_with_its_baud(void) {
	const uint8_t baud[4] = {0x00, 0x10, 0x0E, 0x00}; /* 921600, little-endian */
	dispatch(SYS_CMD_ENTER_UPDATE, sizeof(baud), baud);
	TEST_ASSERT_EQUAL_STRING("enter_update:921600", s_log);
}

static void test_enter_update_zero_baud_means_stay(void) {
	const uint8_t baud[4] = {0, 0, 0, 0};
	dispatch(SYS_CMD_ENTER_UPDATE, sizeof(baud), baud);
	TEST_ASSERT_EQUAL_STRING("enter_update:0", s_log);
}

static void test_enter_update_too_short_is_dropped(void) {
	const uint8_t baud[3] = {0x00, 0x10, 0x0E};
	dispatch(SYS_CMD_ENTER_UPDATE, sizeof(baud), baud);
	TEST_ASSERT_EQUAL_STRING("", s_log);
}

/* The simulation: no hook, no update mode, nothing else touched. */
static void test_enter_update_without_hook_is_ignored(void) {
	dash_app_init(&s_app, &s_skin, &s_render, ROOT, NULL);
	const uint8_t baud[4] = {0x00, 0x10, 0x0E, 0x00};
	dispatch(SYS_CMD_ENTER_UPDATE, sizeof(baud), baud);
	TEST_ASSERT_EQUAL_STRING("", s_log);
}

static void test_fill_device_info_versions_and_platform_fields(void) {
	telemetry_device_info_t info;
	memset(&info, 0xEE, sizeof info);
	dash_app_fill_device_info(&info, "1.4.0", TELEM_DEVINFO_LAYOUT_AB_OTA_KEYS, 1,
							  TELEM_DEVINFO_FLAG_ROLLED_BACK | TELEM_DEVINFO_FLAG_PENDING_VERIFY);

	TEST_ASSERT_EQUAL_UINT8(TELEM_PROTOCOL_MAJOR, info.proto_major);
	TEST_ASSERT_EQUAL_UINT8(TELEM_PROTOCOL_MINOR, info.proto_minor);
	TEST_ASSERT_EQUAL_UINT8(SKIN_SCHEMA_VERSION, info.skin_schema);
	TEST_ASSERT_EQUAL_UINT8(TELEM_DEVINFO_LAYOUT_AB_OTA_KEYS, info.layout);
	TEST_ASSERT_EQUAL_UINT8(1, info.running_slot);
	TEST_ASSERT_EQUAL_HEX8(0x03, info.flags);
	TEST_ASSERT_EQUAL_STRING("1.4.0", info.fw_version);
}

static void test_fill_device_info_pads_the_version_with_nul(void) {
	telemetry_device_info_t info;
	memset(&info, 0xEE, sizeof info);
	dash_app_fill_device_info(&info, "0.0.0-abc", TELEM_DEVINFO_LAYOUT_AB_OTA, 0, 0);

	char expected[TELEM_DEVINFO_FW_VERSION_LEN] = "0.0.0-abc";
	TEST_ASSERT_EQUAL_MEMORY(expected, info.fw_version, sizeof expected);
}

static void test_fill_device_info_truncates_a_long_version(void) {
	telemetry_device_info_t info;
	dash_app_fill_device_info(&info, "0123456789012345678901234567890123456789", TELEM_DEVINFO_LAYOUT_AB_OTA, 0, 0);

	TEST_ASSERT_EQUAL_size_t(TELEM_DEVINFO_FW_VERSION_LEN - 1, strnlen(info.fw_version, sizeof info.fw_version));
	TEST_ASSERT_EQUAL_STRING("0123456789012345678901234567890", info.fw_version);
}

static void test_fill_device_info_null_version_is_empty(void) {
	telemetry_device_info_t info;
	memset(&info, 0xEE, sizeof info);
	dash_app_fill_device_info(&info, NULL, TELEM_DEVINFO_LAYOUT_AB_OTA, 0, 0);

	char expected[TELEM_DEVINFO_FW_VERSION_LEN] = {0};
	TEST_ASSERT_EQUAL_MEMORY(expected, info.fw_version, sizeof expected);
}

/* ── Licence lock (#163) ────────────────────────────────────────────────── */

static const uint8_t k_mac[6] = {0x24, 0x0a, 0xc4, 0x12, 0x34, 0x56};

#define LOCK_TEXT_PREFIX                                                                                               \
	"This dash is not activated.\n\nActivate it at delta.e22labs.com\nMAC 24:0a:c4:12:34:56\nReason: "

static dash_app_boot_opts_t locked_opts(uint8_t state) {
	dash_app_boot_opts_t o = boot_opts();
	o.license.required = true;
	o.license.state = state;
	memcpy(o.license.mac, k_mac, sizeof k_mac);
	return o;
}

static void test_boot_locked_shows_the_lock_text_and_reads_no_skin(void) {
	make_skin("default");
	make_skin("zeta");
	write_active("zeta");
	boot_setup(ROOT, &k_hooks);
	dash_app_boot_opts_t opts = locked_opts(TELEM_LICENSE_MISSING);
	TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_STATE, dash_app_boot_prepare(&s_app, &opts));
	dash_app_boot_finish(&s_app);
	TEST_ASSERT_EQUAL_STRING("error", s_log);
	TEST_ASSERT_EQUAL_STRING(LOCK_TEXT_PREFIX "missing", s_error_msg);
	TEST_ASSERT_EQUAL_STRING("", s_skin.skin_dir);
	TEST_ASSERT_TRUE(s_app.locked);
	TEST_ASSERT_EQUAL_STRING("zeta", active_name());
}

static void test_boot_locked_text_for_every_reason(void) {
	static const uint8_t states[] = {
		TELEM_LICENSE_UNKNOWN,		   TELEM_LICENSE_MISSING,	   TELEM_LICENSE_BAD_LENGTH,
		TELEM_LICENSE_UNKNOWN_VERSION, TELEM_LICENSE_UNKNOWN_KEY,  TELEM_LICENSE_BAD_SIGNATURE,
		TELEM_LICENSE_WRONG_DEVICE,	   TELEM_LICENSE_VERIFY_ERROR, TELEM_LICENSE_STORAGE_ERROR,
	};
	for (size_t i = 0; i < sizeof states / sizeof states[0]; i++) {
		boot_setup(ROOT, NULL);
		dash_app_boot_opts_t opts = locked_opts(states[i]);
		dash_app_boot_prepare(&s_app, &opts);
		dash_app_boot_finish(&s_app);
		char expected[256];
		snprintf(expected, sizeof expected, LOCK_TEXT_PREFIX "%s", dash_app_license_state_name(states[i]));
		TEST_ASSERT_EQUAL_STRING(expected, s_error_msg);
		TEST_ASSERT_TRUE(s_app.locked);
	}
}

static void test_boot_locked_without_storage_still_shows_the_lock_text(void) {
	boot_setup(ROOT, NULL);
	dash_app_boot_opts_t opts = locked_opts(TELEM_LICENSE_WRONG_DEVICE);
	opts.storage_ok = false;
	dash_app_boot_prepare(&s_app, &opts);
	dash_app_boot_finish(&s_app);
	TEST_ASSERT_EQUAL_STRING(LOCK_TEXT_PREFIX "wrong_device", s_error_msg);
}

static void test_boot_license_required_and_valid_boots_the_skin(void) {
	make_skin("default");
	boot_setup(ROOT, NULL);
	dash_app_boot_opts_t opts = locked_opts(TELEM_LICENSE_VALID);
	TEST_ASSERT_EQUAL_INT(ESP_OK, dash_app_boot_prepare(&s_app, &opts));
	dash_app_boot_finish(&s_app);
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/default,load:" ROOT "/default,build", s_log);
	TEST_ASSERT_FALSE(s_app.locked);
}

static void test_boot_license_not_required_never_locks(void) {
	make_skin("default");
	boot_setup(ROOT, NULL);
	dash_app_boot_opts_t opts = boot_opts();
	opts.license = (dash_app_license_t){.required = false, .state = TELEM_LICENSE_MISSING};
	TEST_ASSERT_EQUAL_INT(ESP_OK, dash_app_boot_prepare(&s_app, &opts));
	dash_app_boot_finish(&s_app);
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/default,load:" ROOT "/default,build", s_log);
	TEST_ASSERT_FALSE(s_app.locked);
}

static void test_boot_prepare_clears_a_previous_lock(void) {
	make_skin("default");
	boot_setup(ROOT, NULL);
	dash_app_boot_opts_t opts = locked_opts(TELEM_LICENSE_MISSING);
	dash_app_boot_prepare(&s_app, &opts);
	opts = boot_opts();
	TEST_ASSERT_EQUAL_INT(ESP_OK, dash_app_boot_prepare(&s_app, &opts));
	TEST_ASSERT_FALSE(s_app.locked);
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/default,load:" ROOT "/default", s_log);
}

static void test_locked_dispatch_every_opcode(void) {
	make_skin("abcd");
	boot_setup(ROOT, &k_hooks);
	dash_app_boot_opts_t opts = locked_opts(TELEM_LICENSE_MISSING);
	dash_app_boot_prepare(&s_app, &opts);
	dash_app_boot_finish(&s_app);
	/* A skin and pages, so the filter is the only thing that can stop a command:
	 * without them RELOAD_SKIN and the screen commands record nothing anyway. */
	snprintf(s_skin.skin_dir, sizeof(s_skin.skin_dir), ROOT "/current");
	s_skin.page_count = 3;

	/* Backlight 0 %, screen 0, delta 0, overlay mode 0; 921600 baud for ENTER_UPDATE. */
	static const uint8_t args[4] = {0x00, 0x10, 0x0E, 0x00};
	for (int op = 0; op <= 0xFF; op++) {
		const char *expected = "";
		switch (op) {
		case SYS_CMD_GET_INFO:
			expected = "send_device_info";
			break;
		case SYS_CMD_GET_CERT:
			expected = "send_device_cert";
			break;
		case SYS_CMD_ENTER_UPDATE:
			expected = "enter_update:921600";
			break;
		case SYS_CMD_REBOOT:
			expected = "reboot";
			break;
		default:
			break;
		}
		char msg[32];
		snprintf(msg, sizeof msg, "opcode 0x%02X", op);
		s_log[0] = '\0';
		dispatch((uint8_t)op, 4, args);
		TEST_ASSERT_EQUAL_STRING_MESSAGE(expected, s_log, msg);
	}
	/* Those args are no skin name, so SET_SKIN with one that would be staged. */
	s_log[0] = '\0';
	dispatch_set_skin("abcd");
	TEST_ASSERT_EQUAL_STRING("", s_log);

	TEST_ASSERT_TRUE(s_app.backlight_on);
	TEST_ASSERT_EQUAL_UINT8(0, s_skin.active_page);
	TEST_ASSERT_EQUAL_STRING(ROOT "/current", s_skin.skin_dir);
	TEST_ASSERT_EQUAL_STRING("", active_name());
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_boot_from_active);
	RUN_TEST(test_boot_from_default_without_active);
	RUN_TEST(test_boot_from_default_when_active_names_a_missing_skin);
	RUN_TEST(test_boot_from_first_skin_alphabetically);
	RUN_TEST(test_boot_without_default_uses_first_skin);
	RUN_TEST(test_boot_explicit_dir_ignores_active);
	RUN_TEST(test_boot_explicit_dir_is_not_checked_against_the_catalog);
	RUN_TEST(test_boot_prepare_loads_and_only_finish_builds);
	RUN_TEST(test_boot_without_storage_reads_nothing);
	RUN_TEST(test_boot_no_skin_found);
	RUN_TEST(test_boot_explicit_dir_too_long);
	RUN_TEST(test_boot_explicit_dir_at_the_limit_fits);
	RUN_TEST(test_boot_catalog_path_too_long);
	RUN_TEST(test_boot_assets_fail);
	RUN_TEST(test_boot_skin_json_missing);
	RUN_TEST(test_boot_skin_json_invalid);
	RUN_TEST(test_boot_no_skin_clears_a_stale_skin_dir);
	RUN_TEST(test_boot_build_fails);
	RUN_TEST(test_boot_successful_run_shows_no_error);
	RUN_TEST(test_boot_prepare_clears_the_previous_failure);
	RUN_TEST(test_boot_reload_after_asset_failure_retries_the_boot_skin);
	RUN_TEST(test_boot_reload_after_skin_json_failure_retries_the_boot_skin);
	RUN_TEST(test_init_backlight_starts_on_and_hooks_are_copied);
	RUN_TEST(test_init_without_hooks_leaves_them_null);
	RUN_TEST(test_nop_does_nothing);
	RUN_TEST(test_unknown_opcode_is_ignored);
	RUN_TEST(test_too_short_frames_are_dropped);
	RUN_TEST(test_set_screen_in_range);
	RUN_TEST(test_set_screen_out_of_range_is_ignored);
	RUN_TEST(test_cycle_screen_forward_wraps);
	RUN_TEST(test_cycle_screen_backward_wraps);
	RUN_TEST(test_cycle_screen_delta_larger_than_count);
	RUN_TEST(test_cycle_screen_without_screens_is_ignored);
	RUN_TEST(test_set_skin_runs_the_whole_sequence_in_order);
	RUN_TEST(test_set_skin_nul_padded_name);
	RUN_TEST(test_set_skin_to_current_skin_touches_nothing);
	RUN_TEST(test_set_skin_to_current_skin_retries_from_error_screen);
	RUN_TEST(test_set_skin_rejected_at_stage_calls_no_hook);
	RUN_TEST(test_set_skin_missing_falls_back_to_the_default);
	RUN_TEST(test_set_skin_existing_skin_writes_active_once_and_stages_once);
	RUN_TEST(test_set_skin_missing_with_an_empty_default_stages_once);
	RUN_TEST(test_set_skin_missing_default_with_no_hooks_keeps_the_skin);
	RUN_TEST(test_set_skin_missing_name_equal_to_the_default_stages_once);
	RUN_TEST(test_set_skin_fallback_to_the_current_default_does_not_commit);
	RUN_TEST(test_set_skin_broken_skin_is_rejected_without_fallback);
	RUN_TEST(test_set_skin_invalid_name_is_never_staged);
	RUN_TEST(test_set_skin_rolled_back_is_not_persisted);
	RUN_TEST(test_set_skin_failed_is_not_persisted);
	RUN_TEST(test_set_skin_without_hooks);
	RUN_TEST(test_reload_forces_commit_and_never_persists);
	RUN_TEST(test_reload_without_a_skin_is_ignored);
	RUN_TEST(test_reload_rejected_at_stage_calls_no_hook);
	RUN_TEST(test_set_backlight_off_and_on);
	RUN_TEST(test_set_backlight_partial_and_over_range_mean_on);
	RUN_TEST(test_set_backlight_without_hook_still_records_state);
	RUN_TEST(test_debug_overlay_every_mode_is_accepted);
	RUN_TEST(test_reboot_calls_hook);
	RUN_TEST(test_reboot_without_hook_is_ignored);
	RUN_TEST(test_init_copies_the_send_device_info_hook);
	RUN_TEST(test_get_info_calls_hook);
	RUN_TEST(test_get_info_ignores_extra_args);
	RUN_TEST(test_get_info_without_hook_is_ignored);
	RUN_TEST(test_init_copies_the_send_device_cert_hook);
	RUN_TEST(test_get_cert_calls_hook);
	RUN_TEST(test_get_cert_ignores_extra_args);
	RUN_TEST(test_get_cert_without_hook_is_ignored);
	RUN_TEST(test_init_copies_the_enter_update_hook);
	RUN_TEST(test_enter_update_calls_hook_once_with_its_baud);
	RUN_TEST(test_enter_update_zero_baud_means_stay);
	RUN_TEST(test_enter_update_too_short_is_dropped);
	RUN_TEST(test_enter_update_without_hook_is_ignored);
	RUN_TEST(test_fill_device_info_versions_and_platform_fields);
	RUN_TEST(test_fill_device_info_pads_the_version_with_nul);
	RUN_TEST(test_fill_device_info_truncates_a_long_version);
	RUN_TEST(test_fill_device_info_null_version_is_empty);
	RUN_TEST(test_fill_device_info_leaves_identity_unknown);
	RUN_TEST(test_license_state_table);
	RUN_TEST(test_license_state_names);
	RUN_TEST(test_device_cert_splits_108_bytes_in_two);
	RUN_TEST(test_device_cert_empty_answer);
	RUN_TEST(test_device_cert_frame_count);
	RUN_TEST(test_boot_locked_shows_the_lock_text_and_reads_no_skin);
	RUN_TEST(test_boot_locked_text_for_every_reason);
	RUN_TEST(test_boot_locked_without_storage_still_shows_the_lock_text);
	RUN_TEST(test_boot_license_required_and_valid_boots_the_skin);
	RUN_TEST(test_boot_license_not_required_never_locks);
	RUN_TEST(test_boot_prepare_clears_a_previous_lock);
	RUN_TEST(test_locked_dispatch_every_opcode);
	return UNITY_END();
}
