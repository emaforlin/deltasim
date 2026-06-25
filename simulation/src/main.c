#include "hal/hal.h"
#include "lvgl.h"
#include "render_engine.h"
#include "skin_engine.h"
#include "telemetry_consumer.h"
#include "telemetry_injector.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

typedef struct {
	skin_engine_t *skin;
	uint8_t current_screen;
} sim_screen_nav_t;

static void next_screen_cb(lv_event_t *e) {
	sim_screen_nav_t *nav = lv_event_get_user_data(e);
	nav->current_screen = (nav->current_screen + 1) % nav->skin->screen_count;
	skin_engine_show_screen(nav->skin, nav->current_screen);
}

#define LOG_TAG "SIM"
#define SIM_LOGI(fmt, ...) printf("[I][" LOG_TAG "] " fmt "\n", ##__VA_ARGS__)
#define SIM_LOGE(fmt, ...) fprintf(stderr, "[E][" LOG_TAG "] " fmt "\n", ##__VA_ARGS__)
#define STATS_INTERVAL_MS 5000
#define SIM_TICK_US 10000

static uint64_t now_ms(void) {
	struct timeval tv;
	gettimeofday(&tv, NULL);
	return (uint64_t)tv.tv_sec * 1000 + (uint64_t)tv.tv_usec / 1000;
}

int main(int argc, char **argv) {
	const char *skin_dir = (argc > 1) ? argv[1] : "./assets/test_skin";
	const char *serial_port = NULL;

	for (int i = 1; i < argc - 1; i++) {
		if (strcmp(argv[i], "--serial") == 0)
			serial_port = argv[i + 1];
		if (strcmp(argv[i], "--skin") == 0)
			skin_dir = argv[i + 1];
	}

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
		static sim_screen_nav_t nav;
		nav.skin = &skin;
		nav.current_screen = 0;

		lv_obj_t *btn = lv_button_create(lv_layer_top());
		lv_obj_set_size(btn, 80, 35);
		lv_obj_align(btn, LV_ALIGN_TOP_RIGHT, -10, 10);
		lv_obj_set_style_bg_opa(btn, LV_OPA_70, 0);

		lv_obj_t *label = lv_label_create(btn);
		lv_label_set_text(label, "Next >");
		lv_obj_center(label);

		lv_obj_add_event_cb(btn, next_screen_cb, LV_EVENT_CLICKED, &nav);
	}

	SIM_LOGI("Render engine: %zu binding(s) registered", render.count);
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
		render_updates += (uint32_t)render_engine_poll_telemetry(&render);

		lv_timer_handler();
		frames++;

		/* Periodic stats — mirrors firmware UART task stats logging */
		uint64_t now = now_ms();
		if (now - last_stats_ms >= STATS_INTERVAL_MS) {
			const telemetry_snapshot_t *snap = telemetry_consumer_get_snapshot();
			SIM_LOGI("Stats: pkts=%u errs=%u | render_updates=%u | frames=%u",
					 snap->packets_received, snap->packets_errors, render_updates, frames);

			if (snap->packets_received > 0 && render_updates == 0) {
				SIM_LOGE("Telemetry packets received but zero render updates — check bindings");
			}

			render_updates = 0;
			frames = 0;
			last_stats_ms = now;
		}

		usleep(SIM_TICK_US);
	}
}
