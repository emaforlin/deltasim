/* SDL.h first, for two reasons: SDL_AddEventWatch() for the F5 reload hotkey,
 * and on Windows it renames main() to SDL_main(), which the entry point in
 * SDL2main (linked by vcpkg's SDL2 target, with -Wl,--undefined=WinMain)
 * calls. Without it the link fails with "undefined reference to SDL_main". */
#include <SDL2/SDL.h>

#include "dash_app.h"
#include "hal/hal.h"
#include "lvgl.h"
#include "render_debug.h"
#include "render_engine.h"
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

/* The on-screen "Next >" button is just a local source of CYCLE_SCREEN +1, so
 * it goes through the same dispatch path as a command off the wire. */
static void next_screen_cb(lv_event_t *e) {
	dash_app_t *app = lv_event_get_user_data(e);
	telemetry_command_t cmd = {.command = SYS_CMD_CYCLE_SCREEN, .arg_len = 1, .args = {1}};
	dash_app_dispatch(app, &cmd);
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

	/* ── 3. Pick the skins root ────────────────────────────────────────────
	 * An explicit --skin wins and its parent becomes the root, so SET_SKIN
	 * finds its siblings. Otherwise the root is scanned (FR-13): dash_app picks
	 * the skin. */
	static char skins_root[SKIN_DIR_MAX];

	/* skin_engine_t.skin_dir is SKIN_DIR_MAX, and the asset loader's path
	 * buffers are sized from it, so a longer root cannot be used at all. Fail
	 * loudly and fall back to what --skin alone would do: silently truncating
	 * the root would make every later SET_SKIN resolve against the wrong
	 * directory. (A too-long --skin is reported by dash_app_boot_prepare on the
	 * error screen.) */
	if (skins_root_arg && strlen(skins_root_arg) >= SKIN_DIR_MAX) {
		SIM_LOGE("Path too long (max %d chars), ignored: %s", SKIN_DIR_MAX - 1, skins_root_arg);
		skins_root_arg = NULL;
	}
	if (skins_root_arg) {
		snprintf(skins_root, sizeof(skins_root), "%s", skins_root_arg);
	} else if (skin_dir_arg && strlen(skin_dir_arg) < SKIN_DIR_MAX) {
		parent_dir(skin_dir_arg, skins_root, sizeof(skins_root));
	} else {
		snprintf(skins_root, sizeof(skins_root), "%s", DEFAULT_SKINS_ROOT);
	}
	SIM_LOGI("Skins root: %s", skins_root);

	/* ── 4. Boot the skin ──────────────────────────────────────────────────
	 * The firmware's two phases back to back: a missing or broken skin puts the
	 * error screen up instead of exiting, and F5 retries it. */
	static skin_engine_t skin;
	/* No LVGL lock: LVGL runs on this thread. */
	skin_engine_init(&skin, &render, "", NULL);
	/* System commands. No hooks: there is no backlight to blank or drive and no
	 * chip to restart, so SET_SKIN / RELOAD_SKIN run the firmware's sequence
	 * minus the panel handling. static: the "Next >" button keeps a pointer. */
	static dash_app_t app;
	dash_app_init(&app, &skin, &render, skins_root, NULL);

	const dash_app_boot_opts_t boot = {.storage_ok = true, .default_skin = DEFAULT_SKIN, .explicit_dir = skin_dir_arg};
	dash_app_boot_prepare(&app, &boot);
	dash_app_boot_finish(&app);

	/* Always present: a later SET_SKIN may bring more screens than the boot
	 * skin had, and CYCLE_SCREEN already copes with one screen or none. */
	lv_obj_t *btn = lv_button_create(lv_layer_top());
	lv_obj_set_size(btn, 80, 35);
	lv_obj_align(btn, LV_ALIGN_TOP_RIGHT, -10, 10);
	lv_obj_set_style_bg_opa(btn, LV_OPA_70, 0);

	lv_obj_t *label = lv_label_create(btn);
	lv_label_set_text(label, "Next >");
	lv_obj_center(label);

	lv_obj_add_event_cb(btn, next_screen_cb, LV_EVENT_CLICKED, &app);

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
			dash_app_dispatch(&app, &cmd);
		}

		/* F5, set by reload_hotkey_watch() during the previous
		 * lv_timer_handler(). Same path as a RELOAD_SKIN off the wire. */
		if (reload_requested) {
			reload_requested = false;
			telemetry_command_t reload = {.command = SYS_CMD_RELOAD_SKIN};
			dash_app_dispatch(&app, &reload);
		}

		render_updates += (uint32_t)render_engine_poll_telemetry(&render);
		/* Keeps a led_strip above its threshold blinking between packets. */
		render_engine_tick(&render, lv_tick_get());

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
