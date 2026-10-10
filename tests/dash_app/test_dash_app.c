/**
 * @file test_dash_app.c
 * @brief Unit tests for dash_app_dispatch(): every system-command opcode,
 *        malformed and unknown frames, the screen wrap-around, the skin
 *        switch sequence and its hooks, and when .active is written.
 *
 * The LVGL half of the skin and render engines cannot run here, so this file
 * defines it: the fakes below record each call in one event log, next to the
 * hooks, which is what the ordering tests compare against. skin_catalog is the
 * real one, writing .active into a throwaway skins root under the working
 * directory (ctest runs from the build tree), recreated for every test.
 */

#include "dash_app.h"
#include "skin_catalog.h"
#include "unity.h"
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

esp_err_t skin_engine_stage(const char *skin_dir, skin_staged_t *out) {
	record("stage:%s", skin_dir);
	memset(out, 0, sizeof(*out));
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

void skin_engine_show_screen(skin_engine_t *engine, uint8_t screen_index) {
	record("show:%u", screen_index);
	engine->active_screen = screen_index;
}

int render_engine_refresh_all(render_engine_t *engine) {
	(void)engine;
	record("refresh");
	return 0;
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

void setUp(void) {
	unlink(ACTIVE_PATH);
	rmdir(ROOT);
	make_dir(ROOT);

	s_log[0] = '\0';
	s_stage_err = ESP_OK;
	s_commit_result = SKIN_SWITCH_OK;
	s_discards = 0;

	memset(&s_skin, 0, sizeof(s_skin));
	memset(&s_render, 0, sizeof(s_render));
	snprintf(s_skin.skin_dir, sizeof(s_skin.skin_dir), ROOT "/current");
	s_skin.screen_count = 3;
	s_skin.loaded = true;
	dash_app_init(&s_app, &s_skin, &s_render, ROOT, &k_hooks);
}

void tearDown(void) {
	unlink(ACTIVE_PATH);
	rmdir(ROOT);
}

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
	s_skin.active_screen = 2;
	dispatch_u8(SYS_CMD_CYCLE_SCREEN, 1);
	TEST_ASSERT_EQUAL_STRING("show:0", s_log);
}

static void test_cycle_screen_backward_wraps(void) {
	s_skin.active_screen = 0;
	dispatch_u8(SYS_CMD_CYCLE_SCREEN, (uint8_t)-1);
	TEST_ASSERT_EQUAL_STRING("show:2", s_log);
}

static void test_cycle_screen_delta_larger_than_count(void) {
	s_skin.active_screen = 1;
	dispatch_u8(SYS_CMD_CYCLE_SCREEN, (uint8_t)-5); /* (1 - 5) mod 3 = 2 */
	dispatch_u8(SYS_CMD_CYCLE_SCREEN, 7);			 /* (2 + 7) mod 3 = 0 */
	TEST_ASSERT_EQUAL_STRING("show:2,show:0", s_log);
}

static void test_cycle_screen_without_screens_is_ignored(void) {
	s_skin.screen_count = 0;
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

static void test_set_skin_rejected_at_stage_calls_no_hook(void) {
	s_stage_err = ESP_ERR_NOT_FOUND;
	dispatch_set_skin("missing");
	TEST_ASSERT_EQUAL_STRING("stage:" ROOT "/missing", s_log);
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

int main(void) {
	UNITY_BEGIN();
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
	return UNITY_END();
}
