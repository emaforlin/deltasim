/* SDL.h first, for two reasons: SDL_AddEventWatch() for the F5 reload hotkey,
 * and on Windows it renames main() to SDL_main(), which the entry point in
 * SDL2main (linked by vcpkg's SDL2 target, with -Wl,--undefined=WinMain)
 * calls. Without it the link fails with "undefined reference to SDL_main". */
#include <SDL2/SDL.h>

#include "hal/hal.h"
#include "lvgl.h"
#include "render_debug.h"
#include "render_engine.h"
#include "skin_catalog.h"
#include "skin_engine.h"
#include "telemetry_consumer.h"
#include "telemetry_injector.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

#if RENDER_ENGINE_DEBUG
static void toggle_overlay_cb(lv_event_t *e) {
	(void)e;
	render_debug_overlay_toggle();
}
#endif

#define LOG_TAG "SIM"
#define SIM_LOGI(fmt, ...) printf("[I][" LOG_TAG "] " fmt "\n", ##__VA_ARGS__)
#define SIM_LOGW(fmt, ...) fprintf(stderr, "[W][" LOG_TAG "] " fmt "\n", ##__VA_ARGS__)
#define SIM_LOGE(fmt, ...) fprintf(stderr, "[E][" LOG_TAG "] " fmt "\n", ##__VA_ARGS__)
#define STATS_INTERVAL_MS 5000
#define SIM_TICK_US 10000
#define DEFAULT_SKINS_ROOT "./assets"
#define DEFAULT_SKIN "test_skin"

static uint64_t now_ms(void) {
	struct timeval tv;
	gettimeofday(&tv, NULL);
	return (uint64_t)tv.tv_sec * 1000 + (uint64_t)tv.tv_usec / 1000;
}

/* What dispatch needs beyond the command itself. */
typedef struct {
	skin_engine_t *skin;
	render_engine_t *render;
	const char *skins_root; /* SET_SKIN names resolve against this; .active lives here */
} sim_ctx_t;

/* Common tail of SET_SKIN / RELOAD_SKIN: log the outcome, repaint the new
 * bindings with the latest telemetry, and persist a successful SET_SKIN.
 *
 * @param persist_name  Skin name to write to .active on success, or NULL
 *                      (RELOAD never changes the boot skin). */
static void finish_skin_switch(const sim_ctx_t *ctx, const char *what, skin_switch_result_t result, esp_err_t stage_err,
							   uint64_t start_ms, const char *persist_name) {
	uint64_t took = now_ms() - start_ms;
	if (result == SKIN_SWITCH_REJECTED) {
		SIM_LOGW("%s rejected (0x%x) — current skin kept", what, stage_err);
		return;
	}
	SIM_LOGI("%s: %s in %llu ms (%s, %zu binding(s))", what, skin_switch_result_str(result), (unsigned long long)took,
			 ctx->skin->skin_dir, ctx->render->count);

	/* The new widgets start at their static text, and the poll only forwards
	 * groups that changed since the last one — without this, rare groups
	 * like session_id would stay blank until their next packet. */
	if (result != SKIN_SWITCH_NOOP) {
		render_engine_refresh_all(ctx->render);
	}
	if (result == SKIN_SWITCH_OK && persist_name) {
		skin_catalog_write_active(ctx->skins_root, persist_name);
	}
}

/* Execute one system command (TELEM_PKT_SYSTEM, 0x10).
 *
 * Mirrors fw/main/main.c, minus the two firmware-only actions — the divergent
 * action sets are why dispatch lives in each main rather than a shared
 * component. Called from the main loop, which is also LVGL's thread here, so
 * no lock is needed: the parser thread only touches the consumer's own mutex.
 * That also makes a skin switch simply synchronous: commands queued behind it
 * run afterwards, against the new skin.
 *
 * A missing argument is a malformed frame, not a default — the host is out of
 * sync with the opcode table, so warn and drop rather than guess. Unknown
 * opcodes are likewise non-fatal: a newer exporter may know commands this
 * build does not. */
static void dispatch_system_command(const telemetry_command_t *cmd, const sim_ctx_t *ctx) {
	skin_engine_t *skin = ctx->skin;
#define REQUIRE_ARGS(n)                                                                                                \
	if (cmd->arg_len < (n)) {                                                                                          \
		SIM_LOGW("system cmd 0x%02X (seq %u): expected %d arg(s), got %u", cmd->command, cmd->seq, (int)(n),           \
				 cmd->arg_len);                                                                                        \
		return;                                                                                                        \
	}

	switch ((system_cmd_ops_t)cmd->command) {
	case SYS_CMD_NOP:
		break;

	case SYS_CMD_SET_SCREEN:
		REQUIRE_ARGS(1);
		if (cmd->args[0] >= skin->screen_count) {
			SIM_LOGW("SET_SCREEN %u out of range (skin has %u screen(s))", cmd->args[0], skin->screen_count);
			break;
		}
		SIM_LOGI("SET_SCREEN %u", cmd->args[0]);
		skin_engine_show_screen(skin, cmd->args[0]);
		break;

	case SYS_CMD_CYCLE_SCREEN: {
		REQUIRE_ARGS(1);
		if (skin->screen_count == 0) {
			SIM_LOGW("CYCLE_SCREEN with no screens loaded");
			break;
		}
		/* C's % keeps the sign of the dividend, so a negative delta needs the
		 * extra wrap to land back inside [0, screen_count). */
		int count = skin->screen_count;
		int delta = (int8_t)cmd->args[0];
		int next = ((int)skin->active_screen + delta) % count;
		if (next < 0) {
			next += count;
		}
		SIM_LOGI("CYCLE_SCREEN %+d: %u -> %d", delta, skin->active_screen, next);
		skin_engine_show_screen(skin, (uint8_t)next);
		break;
	}

	case SYS_CMD_SET_SKIN: {
		REQUIRE_ARGS(1);
		/* The name is wire input joined onto a path: skin_catalog is where
		 * "../x", "a/b" and friends get turned away. */
		char name[SKIN_CATALOG_NAME_MAX + 1];
		char dir[SKIN_DIR_MAX];
		if (skin_catalog_name_from_args(cmd->args, cmd->arg_len, name) != ESP_OK) {
			SIM_LOGW("SET_SKIN (seq %u): invalid skin name", cmd->seq);
			break;
		}
		if (skin_catalog_resolve(ctx->skins_root, name, dir, sizeof(dir)) != ESP_OK) {
			SIM_LOGW("SET_SKIN '%s': path under %s too long", name, ctx->skins_root);
			break;
		}
		SIM_LOGI("SET_SKIN '%s' (seq %u)", name, cmd->seq);
		uint64_t start = now_ms();
		esp_err_t stage_err = ESP_OK;
		skin_switch_result_t result = skin_engine_switch(skin, dir, &stage_err);
		finish_skin_switch(ctx, "SET_SKIN", result, stage_err, start, name);
		break;
	}

	case SYS_CMD_RELOAD_SKIN: {
		SIM_LOGI("RELOAD_SKIN %s (seq %u)", skin->skin_dir, cmd->seq);
		uint64_t start = now_ms();
		esp_err_t stage_err = ESP_OK;
		skin_switch_result_t result = skin_engine_reload(skin, &stage_err);
		finish_skin_switch(ctx, "RELOAD_SKIN", result, stage_err, start, NULL);
		break;
	}

	case SYS_CMD_DEBUG_OVERLAY:
		REQUIRE_ARGS(1);
		/* No-op unless RENDER_ENGINE_DEBUG is set — render_debug.h stubs these
		 * out, so no #if is needed here. */
		switch (cmd->args[0]) {
		case 0:
			render_debug_overlay_set_visible(false);
			break;
		case 1:
			render_debug_overlay_set_visible(true);
			break;
		case 2:
			render_debug_overlay_toggle();
			break;
		default:
			SIM_LOGW("DEBUG_OVERLAY: bad mode %u (0=hide 1=show 2=toggle)", cmd->args[0]);
			break;
		}
		break;

	case SYS_CMD_SET_BACKLIGHT:
	case SYS_CMD_REBOOT:
		/* Firmware-only: there is no panel backlight and no chip to restart. */
		SIM_LOGI("system cmd 0x%02X is firmware-only — ignored in simulation", cmd->command);
		break;

	default:
		SIM_LOGW("unknown system command 0x%02X (seq %u), ignored", cmd->command, cmd->seq);
		break;
	}

#undef REQUIRE_ARGS
}

/* The on-screen "Next >" button is just a local source of CYCLE_SCREEN +1, so
 * it goes through the same dispatch path as a command off the wire. */
static void next_screen_cb(lv_event_t *e) {
	const sim_ctx_t *ctx = lv_event_get_user_data(e);
	telemetry_command_t cmd = {.command = SYS_CMD_CYCLE_SCREEN, .arg_len = 1, .args = {1}};
	dispatch_system_command(&cmd, ctx);
}

/* F5 → RELOAD_SKIN: edit skin.json, press F5, see it.
 *
 * An SDL event watch rather than an LVGL key handler: LVGL's keyboard indev
 * only delivers keys to a focused widget, and the dash has none. The watch
 * fires inside SDL_PumpEvents(), which LVGL's SDL driver calls from
 * lv_timer_handler() on this same thread — so the flag needs no locking, and
 * the reload itself runs from the main loop, not from inside SDL. */
static volatile bool reload_requested;

static int reload_hotkey_watch(void *userdata, SDL_Event *event) {
	(void)userdata;
	if (event->type == SDL_KEYDOWN && event->key.keysym.sym == SDLK_F5 && !event->key.repeat) {
		reload_requested = true;
	}
	return 0;
}

/* Directory part of @p path, into @p out: "./assets/test_skin" -> "./assets".
 * Trailing slashes on @p path are ignored; a bare name yields ".".
 * Caller guarantees @p path fits in @p out_len. */
static void parent_dir(const char *path, char *out, size_t out_len) {
	snprintf(out, out_len, "%s", path);
	size_t len = strlen(out);
	while (len > 1 && (out[len - 1] == '/' || out[len - 1] == '\\')) {
		out[--len] = '\0';
	}
	char *slash = strrchr(out, '/');
	char *bslash = strrchr(out, '\\');
	if (bslash > slash) {
		slash = bslash;
	}
	if (!slash) {
		snprintf(out, out_len, ".");
	} else if (slash == out) {
		out[1] = '\0'; /* "/skin" -> "/" */
	} else {
		*slash = '\0';
	}
}

static void print_usage(void) {
	printf("Usage: simulation_main [<skin_dir>] [--skin <dir>] [--skins-root <dir>] [--serial <port>]\n"
		   "                       [--trace] [--overlay]\n"
		   "  --skin        Boot this skin directory. Its parent becomes the skins root.\n"
		   "  --skins-root  Directory holding the skins (default " DEFAULT_SKINS_ROOT "). Without\n"
		   "                --skin, boots the skin named in <root>/.active, else '" DEFAULT_SKIN "',\n"
		   "                else the first skin found.\n"
		   "  F5 in the window reloads the current skin from disk.\n");
}

int main(int argc, char **argv) {
	/* Logs piped to a file or `tee` would otherwise sit in a full buffer and
	 * be lost when the window is closed. Unbuffered, not line-buffered:
	 * MSVCRT treats _IOLBF as full buffering. */
	setvbuf(stdout, NULL, _IONBF, 0);
	setvbuf(stderr, NULL, _IONBF, 0); /* MinGW buffers a redirected stderr too */

	/* argv[1] is the skin dir only when it is a path, not a flag. */
	const char *skin_dir_arg = (argc > 1 && argv[1][0] != '-') ? argv[1] : NULL;
	const char *skins_root_arg = NULL;
	const char *serial_port = NULL;
	bool trace = false;
	bool overlay = false;

	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
			print_usage();
			return 0;
		}
		if (strcmp(argv[i], "--trace") == 0)
			trace = true;
		if (strcmp(argv[i], "--overlay") == 0)
			overlay = true;
		if (i >= argc - 1)
			continue;
		if (strcmp(argv[i], "--serial") == 0)
			serial_port = argv[i + 1];
		if (strcmp(argv[i], "--skin") == 0)
			skin_dir_arg = argv[i + 1];
		if (strcmp(argv[i], "--skins-root") == 0)
			skins_root_arg = argv[i + 1];
	}

#if !RENDER_ENGINE_DEBUG
	if (trace || overlay) {
		SIM_LOGE("--trace/--overlay need the debug build: make config DEBUG_RENDER=1 && make build");
	}
#endif

	/* ── 1. Init LVGL + display ────────────────────────────────────────── */
	SIM_LOGI("Initializing LVGL + SDL display...");
	lv_init();
	sdl_hal_init(1024, 600);

	/* ── 2. Init render engine ─────────────────────────────────────────── */
	static render_engine_t render;
	render_engine_init(&render);

	/* ── 3. Pick the boot skin ─────────────────────────────────────────────
	 * An explicit --skin wins and its parent becomes the root, so SET_SKIN
	 * finds its siblings. Otherwise the root is scanned (FR-13). */
	static char skins_root[SKIN_DIR_MAX];
	char boot_dir[SKIN_DIR_MAX] = "";
	const char *boot_error = NULL; /* set when no skin is even attempted */

	/* skin_engine_t.skin_dir is SKIN_DIR_MAX, and the asset loader's path
	 * buffers are sized from it, so a longer path cannot be used at all. Fail
	 * loudly: silently truncating the root would make every later SET_SKIN
	 * resolve against the wrong directory. */
	const char *too_long = NULL;
	if (skin_dir_arg && strlen(skin_dir_arg) >= SKIN_DIR_MAX) {
		too_long = skin_dir_arg;
	} else if (skins_root_arg && strlen(skins_root_arg) >= SKIN_DIR_MAX) {
		too_long = skins_root_arg;
	}

	if (too_long) {
		SIM_LOGE("Path too long (max %d chars): %s", SKIN_DIR_MAX - 1, too_long);
		snprintf(skins_root, sizeof(skins_root), "%s", DEFAULT_SKINS_ROOT);
		boot_error = "Skin path too long";
	} else if (skin_dir_arg) {
		if (skins_root_arg) {
			snprintf(skins_root, sizeof(skins_root), "%s", skins_root_arg);
		} else {
			parent_dir(skin_dir_arg, skins_root, sizeof(skins_root));
		}
		snprintf(boot_dir, sizeof(boot_dir), "%s", skin_dir_arg);
	} else {
		snprintf(skins_root, sizeof(skins_root), "%s", skins_root_arg ? skins_root_arg : DEFAULT_SKINS_ROOT);
		char name[SKIN_CATALOG_NAME_MAX + 1];
		if (skin_catalog_select_boot(skins_root, DEFAULT_SKIN, name) != ESP_OK) {
			boot_error = "No skin found";
		} else if (skin_catalog_resolve(skins_root, name, boot_dir, sizeof(boot_dir)) != ESP_OK) {
			boot_error = "Skin path too long";
		}
	}
	SIM_LOGI("Skins root: %s", skins_root);

	/* ── 4. Load the skin ──────────────────────────────────────────────────
	 * Through the same switch path as SET_SKIN: a missing or broken skin puts
	 * the error screen up instead of exiting, and F5 retries it. skin_dir is
	 * seeded first so that retry works even when staging rejected the skin. */
	static skin_engine_t skin;
	/* No LVGL lock: LVGL runs on this thread. */
	skin_engine_init(&skin, &render, boot_dir, NULL);
	/* static: the "Next >" button keeps a pointer to it. */
	static sim_ctx_t ctx;
	ctx = (sim_ctx_t){.skin = &skin, .render = &render, .skins_root = skins_root};

	if (boot_error) {
		char msg[SKIN_DIR_MAX + 64];
		snprintf(msg, sizeof(msg), "%s under\n%s", boot_error, skins_root);
		skin_engine_show_error(&skin, msg);
	} else {
		esp_err_t stage_err = ESP_OK;
		skin_switch_result_t result = skin_engine_switch(&skin, boot_dir, &stage_err);
		if (result == SKIN_SWITCH_REJECTED) {
			char msg[SKIN_DIR_MAX + 64];
			snprintf(msg, sizeof(msg), "Skin '%s' could not be read\n(missing or invalid skin.json)", boot_dir);
			skin_engine_show_error(&skin, msg);
		}
		SIM_LOGI("Boot skin %s: %s", boot_dir, skin_switch_result_str(result));
	}

	/* Always present: a later SET_SKIN may bring more screens than the boot
	 * skin had, and CYCLE_SCREEN already copes with one screen or none. */
	lv_obj_t *btn = lv_button_create(lv_layer_top());
	lv_obj_set_size(btn, 80, 35);
	lv_obj_align(btn, LV_ALIGN_TOP_RIGHT, -10, 10);
	lv_obj_set_style_bg_opa(btn, LV_OPA_70, 0);

	lv_obj_t *label = lv_label_create(btn);
	lv_label_set_text(label, "Next >");
	lv_obj_center(label);

	lv_obj_add_event_cb(btn, next_screen_cb, LV_EVENT_CLICKED, &ctx);

	SDL_AddEventWatch(reload_hotkey_watch, NULL);

	/* ── 4b. Debug instrumentation (no-ops without DEBUG_RENDER) ───────── */
	render_engine_set_trace(&render, trace);
#if RENDER_ENGINE_DEBUG
	/* Always on in a debug build: this is what draws the pink outlines.
	 * --overlay only decides whether the background-binding panel starts
	 * open — the "dbg" button toggles it either way. */
	render_debug_overlay_create(&render);
	render_debug_overlay_set_visible(overlay);

	lv_obj_t *dbg_btn = lv_button_create(lv_layer_top());
	lv_obj_set_size(dbg_btn, 60, 35);
	lv_obj_align(dbg_btn, LV_ALIGN_TOP_RIGHT, -100, 10);
	lv_obj_set_style_bg_opa(dbg_btn, LV_OPA_70, 0);

	lv_obj_t *dbg_label = lv_label_create(dbg_btn);
	lv_label_set_text(dbg_label, "dbg");
	lv_obj_center(dbg_label);

	lv_obj_add_event_cb(dbg_btn, toggle_overlay_cb, LV_EVENT_CLICKED, NULL);
#endif

	SIM_LOGI("Render engine: %zu binding(s) registered", render.count);
	render_engine_dump_bindings(&render);
	if (skin.loaded && render.count == 0) {
		SIM_LOGE("No bindings registered — labels will not update. "
				 "Check that skin.json uses valid binding keys (e.g. \"powertrain.rpm\")");
	}

	/* ── 5. Start telemetry producer thread ─────────────────────────────── */
	SIM_LOGI("Starting telemetry %s...", serial_port ? "serial reader" : "synthetic generator");
	injector_args_t args = {.serial_port = serial_port};
	pthread_t tid;
	pthread_create(&tid, NULL, telemetry_thread, &args);

	/* ── 6. Main loop: poll telemetry → update render → tick LVGL ──────── */
	SIM_LOGI("Entering main loop (tick=%d us, stats every %d ms)", SIM_TICK_US, STATS_INTERVAL_MS);

	uint64_t last_stats_ms = now_ms();
	uint32_t render_updates = 0;
	uint32_t frames = 0;

	while (1) {
		/* Drain before the poll so a SET_SCREEN in this window is reflected by
		 * the same frame. `while`, not `if`: the FIFO exists precisely so two
		 * commands arriving inside one poll window both execute, in order. */
		telemetry_command_t cmd;
		while (telemetry_consumer_take_command(&cmd)) {
			dispatch_system_command(&cmd, &ctx);
		}

		/* F5, set by reload_hotkey_watch() during the previous
		 * lv_timer_handler(). Same path as a RELOAD_SKIN off the wire. */
		if (reload_requested) {
			reload_requested = false;
			telemetry_command_t reload = {.command = SYS_CMD_RELOAD_SKIN};
			dispatch_system_command(&reload, &ctx);
		}

		render_updates += (uint32_t)render_engine_poll_telemetry(&render);

		lv_timer_handler();
		frames++;

		/* Periodic stats — mirrors firmware UART task stats logging */
		uint64_t now = now_ms();
		if (now - last_stats_ms >= STATS_INTERVAL_MS) {
			const telemetry_snapshot_t *snap = telemetry_consumer_get_snapshot();
			SIM_LOGI("Stats: pkts=%u errs=%u | render_updates=%u | frames=%u", snap->packets_received,
					 snap->packets_errors, render_updates, frames);

			if (snap->packets_received > 0 && render_updates == 0) {
				SIM_LOGE("Telemetry packets received but zero render updates — check bindings");
			}

#if RENDER_ENGINE_DEBUG
			/* Split cumulative binding updates by screen ownership — background
			 * screens keep updating, since the active-screen filter is off. */
			render_target_t active = (render_target_t)lv_screen_active();
			uint32_t on_active = 0, on_bg = 0;
			for (size_t i = 0; i < render.count; i++) {
				if (render.bindings[i].screen == active) {
					on_active += render.bindings[i].update_count;
				} else {
					on_bg += render.bindings[i].update_count;
				}
			}
			SIM_LOGI("Bindings (cumulative): %u update(s) on active screen '%s', %u on background screen(s)", on_active,
					 render_engine_screen_name(&render, active), on_bg);
#endif

			render_updates = 0;
			frames = 0;
			last_stats_ms = now;
		}

		usleep(SIM_TICK_US);
	}
}
