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

static uint64_t now_ms(void) {
	struct timeval tv;
	gettimeofday(&tv, NULL);
	return (uint64_t)tv.tv_sec * 1000 + (uint64_t)tv.tv_usec / 1000;
}

/* Execute one system command (TELEM_PKT_SYSTEM, 0x10).
 *
 * Mirrors fw/main/main.c, minus the two firmware-only actions — the divergent
 * action sets are why dispatch lives in each main rather than a shared
 * component. Called from the main loop, which is also LVGL's thread here, so
 * no lock is needed: the parser thread only touches the consumer's own mutex.
 *
 * A missing argument is a malformed frame, not a default — the host is out of
 * sync with the opcode table, so warn and drop rather than guess. Unknown
 * opcodes are likewise non-fatal: a newer exporter may know commands this
 * build does not. */
static void dispatch_system_command(const telemetry_command_t *cmd, skin_engine_t *skin) {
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

	case SYS_CMD_SET_SKIN:
	case SYS_CMD_RELOAD_SKIN:
		/* Spec'd on the wire, still inert — but no longer because teardown is
		 * unsafe. skin_engine_unload() now detaches the bindings and the debug
		 * overlay before deleting the widgets, and frees the assets last, so a
		 * skin can be torn down and rebuilt without dangling pointers or leaks
		 * (#48). What is missing is the other half: skin_engine_reload() /
		 * skin_engine_switch() to build the replacement. */
		SIM_LOGW("system cmd 0x%02X (skin switch/reload) not supported yet — ignored", cmd->command);
		break;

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
	skin_engine_t *skin = lv_event_get_user_data(e);
	telemetry_command_t cmd = {.command = SYS_CMD_CYCLE_SCREEN, .arg_len = 1, .args = {1}};
	dispatch_system_command(&cmd, skin);
}

int main(int argc, char **argv) {
	/* argv[1] is the skin dir only when it is a path, not a flag. */
	const char *skin_dir = (argc > 1 && argv[1][0] != '-') ? argv[1] : "./assets/test_skin";
	const char *serial_port = NULL;
	bool trace = false;
	bool overlay = false;

	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--trace") == 0)
			trace = true;
		if (strcmp(argv[i], "--overlay") == 0)
			overlay = true;
		if (i >= argc - 1)
			continue;
		if (strcmp(argv[i], "--serial") == 0)
			serial_port = argv[i + 1];
		if (strcmp(argv[i], "--skin") == 0)
			skin_dir = argv[i + 1];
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

	/* ── 3. Load skin (parse JSON + load assets) ───────────────────────── */
	static skin_engine_t skin;
	esp_err_t err = skin_engine_init(&skin, &render, skin_dir);
	if (err != ESP_OK) {
		SIM_LOGE("skin_engine_init failed: 0x%x", err);
		return 1;
	}

	err = skin_engine_load_assets(&skin);
	if (err != ESP_OK) {
		SIM_LOGE("skin_engine_load_assets failed: 0x%x — check skin path: %s", err, skin_dir);
		return 1;
	}

	/* ── 4. Build UI (create LVGL widgets + register bindings) ─────────── */
	err = skin_engine_build_ui(&skin);
	if (err != ESP_OK) {
		SIM_LOGE("skin_engine_build_ui failed: 0x%x", err);
		return 1;
	}

	if (skin.screen_count > 1) {
		lv_obj_t *btn = lv_button_create(lv_layer_top());
		lv_obj_set_size(btn, 80, 35);
		lv_obj_align(btn, LV_ALIGN_TOP_RIGHT, -10, 10);
		lv_obj_set_style_bg_opa(btn, LV_OPA_70, 0);

		lv_obj_t *label = lv_label_create(btn);
		lv_label_set_text(label, "Next >");
		lv_obj_center(label);

		lv_obj_add_event_cb(btn, next_screen_cb, LV_EVENT_CLICKED, &skin);
	}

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
	if (render.count == 0) {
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
			dispatch_system_command(&cmd, &skin);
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
