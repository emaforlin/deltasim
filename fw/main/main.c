#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_log_level.h"
#include "esp_private/esp_clk.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "i2c.h"
#include "io_extension.h"
#include "lvgl_port.h"
#include "render_debug.h"
#include "render_engine.h"
#include "render_formatters.h"
#include "rgb_lcd_port.h"
#include "sd.h"
#include "skin_catalog.h"
#include "skin_engine.h"
#include "telemetry_consumer.h"
#include "telemetry_protocol.h"
#include <dirent.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static const char *TAG = "MAIN";
static const char *UART_TASK_TAG = "UART_READ";

#define ECHO_UART_PORT_NUM UART_NUM_0
#define UART_TASK_STACK_SIZE 4096
#define SERIAL_BUF_SIZE 256

/* The render loop runs a whole skin switch inline: command dispatch -> skin
 * commit -> asset load through FatFS -> LVGL widget build, with logging on
 * top. That overflowed app_main's 3584-byte main task on real hardware, so the
 * loop gets its own task with an explicit stack instead of depending on
 * CONFIG_ESP_MAIN_TASK_STACK_SIZE in whatever sdkconfig is in use. Each switch
 * logs the remaining headroom ("stack min free"). */
#define RENDER_TASK_STACK_SIZE 8192
#define RENDER_TASK_PRIORITY 1 /* same as the app_main task it replaces */
#define RENDER_TASK_CORE 0

void uart_task(void *pvParameters) {
	// Configure a temporary buffer for the incoming data
	uint8_t *buffer = (uint8_t *)malloc(SERIAL_BUF_SIZE);
	if (buffer == NULL) {
		ESP_LOGE(UART_TASK_TAG, "Failed to allocate buffer");
		vTaskDelete(NULL);
		return;
	}

	// Initialize UART driver (pin assignments should be added here)
	uart_config_t uart_config = {
		.baud_rate = 115200,
		.data_bits = UART_DATA_8_BITS,
		.parity = UART_PARITY_DISABLE,
		.stop_bits = UART_STOP_BITS_1,
		.flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
		.source_clk = UART_SCLK_DEFAULT,
	};
	uart_driver_install(ECHO_UART_PORT_NUM, SERIAL_BUF_SIZE * 2, 0, 0, NULL, 0);
	uart_param_config(ECHO_UART_PORT_NUM, &uart_config);
	// Set UART pins (TX, RX, RTS, CTS)
	uart_set_pin(ECHO_UART_PORT_NUM, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);

	ESP_LOGI(UART_TASK_TAG, "UART task started");

	uint32_t packets_ok = 0;
	uint32_t packets_crc_fail = 0;
	uint32_t last_stats_time = 0;

	while (1) {
		// Read data from the UART
		int n = uart_read_bytes(ECHO_UART_PORT_NUM, buffer, (SERIAL_BUF_SIZE - 1), 20 / portTICK_PERIOD_MS);

		if (n > 0) {
			for (int i = 0; i < n; i++) {
				telemetry_status_t status = telemetry_consumer_feed_byte(buffer[i]);
				if (status == TELEM_PACKET_READY) {
					packets_ok++;
					// telemetry_dashboard_t dash;
					// if (telemetry_consumer_get_dashboard(&dash)) {
					// 	// Only log if data has changed (to reduce spam)
					// 	static uint16_t last_rpm = 0;
					// 	static uint16_t last_speed = 0;
					// 	if (dash.rpm != last_rpm ||
					// 		dash.speed_kph != last_speed) {
					// 		ESP_LOGI(
					// 			UART_TASK_TAG,
					// 			"Dashboard: RPM=%d, Speed=%d km/h, Gear=%d",
					// 			dash.rpm, dash.speed_kph, dash.gear);
					// 		last_rpm = dash.rpm;
					// 		last_speed = dash.speed_kph;
					// 	}
					// }
				} else if (status == TELEM_ERR_CRC) {
					packets_crc_fail++;
				} else if (status == TELEM_ERR_UNKNOWN_TYPE) {
					ESP_LOGW(UART_TASK_TAG, "unknown packet type");
				}
			}
		}

		// Print statistics every 5 seconds
		uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;
		if (now - last_stats_time >= 5000) {
			ESP_LOGI(UART_TASK_TAG, "Stats: OK=%lu, CRC_FAIL=%lu (%.1f%% success)", packets_ok, packets_crc_fail,
					 packets_ok > 0 ? (100.0f * packets_ok / (packets_ok + packets_crc_fail)) : 0.0f);
			last_stats_time = now;
		}

		/* Yield to allow IDLE task to run and reset watchdog. 5 ms rather than 1
		 * cuts wake-ups 5x while staying far inside the RX buffer's headroom:
		 * 115200 baud is ~11.5 B/ms, so ~58 bytes accumulate per period against
		 * a 512-byte driver buffer. */
		vTaskDelay(pdMS_TO_TICKS(5));
	}
	// Free the buffer and uninstall driver if the task ends (e.g., via a
	// condition)
	free(buffer);
	uart_driver_delete(ECHO_UART_PORT_NUM);
}

static void sd_print_directory(const char *path) {
	DIR *dir = opendir(path);
	if (!dir) {
		ESP_LOGE(TAG, "Failed to open directory %s", path);
		return;
	}

	struct dirent *entry;
	while ((entry = readdir(dir)) != NULL) {
		// Ignore '.' and '..'
		if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
			continue;
		}

		size_t path_len = strlen(path);
		size_t name_len = strlen(entry->d_name);
		size_t full_len = path_len + name_len + 2;
		char *full_path = malloc(full_len);
		if (!full_path) {
			ESP_LOGE(TAG, "Failed to allocate memory for path");
			continue;
		}

		sprintf(full_path, "%s/%s", path, entry->d_name);

		struct stat entry_stat;
		if (stat(full_path, &entry_stat) == 0) {
			if (S_ISDIR(entry_stat.st_mode)) {
				ESP_LOGI(TAG, "DIR : %s", full_path);
				sd_print_directory(full_path);
			} else {
				ESP_LOGI(TAG, "FILE: %s (%ld bytes)", full_path, entry_stat.st_size);
			}
		} else {
			ESP_LOGE(TAG, "Failed to stat %s", full_path);
		}

		free(full_path);
	}
	closedir(dir);
}

/* What dispatch needs beyond the command itself. Owned by app_main. */
typedef struct {
	skin_engine_t *skin;
	render_engine_t *render;
	bool backlight_on;	 /* last state the host asked for; a skin switch restores it */
	bool resync_pending; /* a switch touched the display; resync after unlock */
} dash_ctx_t;

static void set_backlight(bool on) {
	if (on) {
		wavesahre_rgb_lcd_bl_on();
	} else {
		wavesahre_rgb_lcd_bl_off();
	}
}

/* SET_SKIN / RELOAD_SKIN, after the target skin has been staged.
 *
 * Staging (parse only, no LVGL) already happened in the caller, so a typo or
 * broken JSON never gets here and never blanks the screen. From here on the
 * old skin will be torn down, which means SD reads into PSRAM while the RGB
 * DMA streams from it — the contention behind the boot-time tearing
 * (docs/lcd-boot-investigation.md). So this mirrors boot: backlight off now,
 * and the render loop does the 200 ms settle + waveshare_rgb_lcd_restart() +
 * backlight restore once it has released the LVGL lock.
 *
 * The LVGL lock is held throughout, deliberately: the LVGL task then writes no
 * frames, so the CPU adds no PSRAM traffic of its own while the SD DMA runs,
 * and the frozen frame is dark anyway.
 *
 * @param persist_name  Name to record in .active on success; NULL for RELOAD. */
static void commit_skin_switch(dash_ctx_t *ctx, const char *what, skin_staged_t *staged, bool force,
							   const char *persist_name) {
	/* Checked before blanking: a switch to the skin already on screen would
	 * otherwise flash the backlight for nothing. */
	if (!force && skin_engine_is_current(ctx->skin, staged->dir)) {
		ESP_LOGI(TAG, "%s: %s already active — nothing to do", what, staged->dir);
		skin_staged_discard(staged);
		return;
	}

	int64_t start_us = esp_timer_get_time();
	size_t psram_before = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
	size_t internal_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);

	set_backlight(false);
	skin_switch_result_t result = skin_engine_commit(ctx->skin, staged, force);

	/* The new widgets start at their static text, and the poll only forwards
	 * groups that changed since the last one — without this, rare groups
	 * like session_id would stay blank until their next packet. */
	render_engine_refresh_all(ctx->render);

	/* Written while the backlight is still off, so a glitch from the SD write
	 * is hidden as well. A failed write is logged by skin_catalog and does
	 * not undo the switch. */
	if (result == SKIN_SWITCH_OK && persist_name) {
		skin_catalog_write_active(CONFIG_SKIN_ENGINE_ROOT, persist_name);
	}
	ctx->resync_pending = true;

	ESP_LOGI(TAG,
			 "%s: %s in %lld ms (%s, %zu binding(s)) | PSRAM free %zu -> %zu (largest block %zu) | "
			 "internal free %zu -> %zu | stack min free %u",
			 what, skin_switch_result_str(result), (long long)((esp_timer_get_time() - start_us) / 1000),
			 ctx->skin->skin_dir, ctx->render->count, psram_before, heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
			 heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM), internal_before,
			 heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)uxTaskGetStackHighWaterMark(NULL));
}

/* Execute one system command (TELEM_PKT_SYSTEM, 0x10).
 *
 * Called from the render loop, never from the parser: every action below is
 * an LVGL call, and the parser runs in uart_task with no LVGL lock held. The
 * caller must already hold lvgl_port_lock(). A skin switch runs to completion
 * right here, so commands queued behind it apply to the new skin.
 *
 * A missing argument is a malformed frame, not a default — the host is out of
 * sync with the opcode table, so warn and drop rather than guess. Unknown
 * opcodes are likewise non-fatal: a newer exporter may know commands this
 * firmware does not. */
static void dispatch_system_command(const telemetry_command_t *cmd, dash_ctx_t *ctx) {
	skin_engine_t *skin = ctx->skin;
#define REQUIRE_ARGS(n)                                                                                                \
	if (cmd->arg_len < (n)) {                                                                                          \
		ESP_LOGW(TAG, "system cmd 0x%02X (seq %u): expected %d arg(s), got %u", cmd->command, cmd->seq, (int)(n),      \
				 cmd->arg_len);                                                                                        \
		return;                                                                                                        \
	}

	switch ((system_cmd_ops_t)cmd->command) {
	case SYS_CMD_NOP:
		break;

	case SYS_CMD_SET_SCREEN:
		REQUIRE_ARGS(1);
		if (cmd->args[0] >= skin->screen_count) {
			ESP_LOGW(TAG, "SET_SCREEN %u out of range (skin has %u screen(s))", cmd->args[0], skin->screen_count);
			break;
		}
		ESP_LOGI(TAG, "SET_SCREEN %u", cmd->args[0]);
		skin_engine_show_screen(skin, cmd->args[0]);
		break;

	case SYS_CMD_CYCLE_SCREEN: {
		REQUIRE_ARGS(1);
		if (skin->screen_count == 0) {
			ESP_LOGW(TAG, "CYCLE_SCREEN with no screens loaded");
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
		ESP_LOGI(TAG, "CYCLE_SCREEN %+d: %u -> %d", delta, skin->active_screen, next);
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
			ESP_LOGW(TAG, "SET_SKIN (seq %u): invalid skin name", cmd->seq);
			break;
		}
		if (skin_catalog_resolve(CONFIG_SKIN_ENGINE_ROOT, name, dir, sizeof(dir)) != ESP_OK) {
			ESP_LOGW(TAG, "SET_SKIN '%s': path too long", name);
			break;
		}
		ESP_LOGI(TAG, "SET_SKIN '%s' (seq %u)", name, cmd->seq);

		skin_staged_t staged;
		esp_err_t err = skin_engine_stage(dir, &staged);
		if (err != ESP_OK) {
			ESP_LOGW(TAG, "SET_SKIN '%s' rejected (%s) — current skin kept", name, esp_err_to_name(err));
			break;
		}
		commit_skin_switch(ctx, "SET_SKIN", &staged, false, name);
		break;
	}

	case SYS_CMD_RELOAD_SKIN: {
		ESP_LOGI(TAG, "RELOAD_SKIN %s (seq %u)", skin->skin_dir, cmd->seq);
		if (skin->skin_dir[0] == '\0') {
			ESP_LOGW(TAG, "RELOAD_SKIN: no skin to reload");
			break;
		}
		skin_staged_t staged;
		esp_err_t err = skin_engine_stage(skin->skin_dir, &staged);
		if (err != ESP_OK) {
			ESP_LOGW(TAG, "RELOAD_SKIN rejected (%s) — current skin kept", esp_err_to_name(err));
			break;
		}
		commit_skin_switch(ctx, "RELOAD_SKIN", &staged, true, NULL);
		break;
	}

	case SYS_CMD_SET_BACKLIGHT: {
		REQUIRE_ARGS(1);
		uint8_t pct = cmd->args[0];
		if (pct > 100) {
			ESP_LOGW(TAG, "SET_BACKLIGHT %u out of range, clamping to 100", pct);
			pct = 100;
		}
		/* The backlight pin is a plain GPIO — rgb_lcd_port exposes only on/off.
		 * The arg stays a percentage so the wire format survives real dimming,
		 * which needs LEDC PWM on the backlight GPIO (separate work). */
		if (pct > 0 && pct < 100) {
			ESP_LOGI(TAG, "SET_BACKLIGHT %u%%: no PWM on this pin, treating as full on", pct);
		}
		/* Remembered so a later skin switch restores what the host asked for
		 * rather than forcing the panel back on. */
		ctx->backlight_on = pct > 0;
		/* Mid-resync the render loop owns the backlight and applies
		 * backlight_on when it is done; switching it on here would expose
		 * the not-yet-resynced panel. */
		if (!ctx->resync_pending) {
			set_backlight(ctx->backlight_on);
		}
		break;
	}

	case SYS_CMD_DEBUG_OVERLAY:
		REQUIRE_ARGS(1);
		/* No-op unless CONFIG_RENDER_ENGINE_DEBUG is set — render_debug.h stubs
		 * these out, so no #ifdef is needed here. */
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
			ESP_LOGW(TAG, "DEBUG_OVERLAY: bad mode %u (0=hide 1=show 2=toggle)", cmd->args[0]);
			break;
		}
		break;

	case SYS_CMD_REBOOT:
		ESP_LOGW(TAG, "REBOOT requested by host (seq %u)", cmd->seq);
		esp_restart(); /* does not return */
		break;

	default:
		ESP_LOGW(TAG, "unknown system command 0x%02X (seq %u), ignored", cmd->command, cmd->seq);
		break;
	}

#undef REQUIRE_ARGS
}

static void render_task(void *arg);

void app_main(void) {
	esp_log_level_set("*", ESP_LOG_DEBUG);

	// 0. Telemetry parser state + ctx mutex. Must run before any task or the
	//    render loop touches the consumer API.
	telemetry_consumer_init();

	// 1. Initialize hardware peripherals
	ESP_LOGI(TAG, "Initializing I2C and IO expander...");
	DEV_I2C_Init();
	IO_EXTENSION_Init();

	// 2. Reset LCD and touch via IO expander before panel init
	ESP_LOGI(TAG, "Resetting LCD and touch controller...");
	IO_EXTENSION_Output(IO_EXTENSION_IO_3, 0);
	IO_EXTENSION_Output(IO_EXTENSION_IO_1, 0);
	vTaskDelay(pdMS_TO_TICKS(20));
	IO_EXTENSION_Output(IO_EXTENSION_IO_3, 1);
	IO_EXTENSION_Output(IO_EXTENSION_IO_1, 1);
	vTaskDelay(pdMS_TO_TICKS(100));

	// 3. SD card I/O — all reads before RGB LCD starts DMA from PSRAM
	ESP_LOGI(TAG, "Initializing SD card...");
	bool sd_ok = (sd_mmc_init() == ESP_OK);
	if (!sd_ok) {
		ESP_LOGW(TAG, "SD card not available; will use fallback skin");
	} else {
		ESP_LOGI(TAG, "SD card initialized");
		sd_print_directory("/sdcard");
	}

	static render_engine_t render;
	render_engine_init(&render);

	/* Pick the boot skin while still in the SD-safe window: .active (the last
	 * SET_SKIN), then CONFIG_SKIN_ENGINE_DEFAULT_SKIN, then the first skin on
	 * the card. Whatever fails leaves a message for the error screen, which
	 * needs LVGL and so is shown after step 5. */
	static char boot_error[SKIN_DIR_MAX + 64];
	char boot_dir[SKIN_DIR_MAX] = "";
	char boot_name[SKIN_CATALOG_NAME_MAX + 1];

	if (!sd_ok) {
		snprintf(boot_error, sizeof(boot_error), "No SD card");
	} else if (skin_catalog_select_boot(CONFIG_SKIN_ENGINE_ROOT, CONFIG_SKIN_ENGINE_DEFAULT_SKIN, boot_name) != ESP_OK) {
		snprintf(boot_error, sizeof(boot_error), "No skin found under\n%s", CONFIG_SKIN_ENGINE_ROOT);
	} else if (skin_catalog_resolve(CONFIG_SKIN_ENGINE_ROOT, boot_name, boot_dir, sizeof(boot_dir)) != ESP_OK) {
		snprintf(boot_error, sizeof(boot_error), "Skin path too long:\n%s", boot_name);
	}

	/* skin_dir is seeded even when loading fails, so a RELOAD_SKIN from the
	 * error screen retries the same skin. */
	static skin_engine_t skin;
	/* The board's LVGL port lock, for the library's own skin_engine_load(). This
	 * file takes the same lock itself around the boot build and the render loop. */
	static const skin_engine_lock_ops_t lvgl_lock = {.lock = lvgl_port_lock, .unlock = lvgl_port_unlock};
	ESP_ERROR_CHECK(skin_engine_init(&skin, &render, boot_dir, &lvgl_lock));

	if (boot_dir[0] != '\0') {
		esp_err_t err = skin_engine_load_assets(&skin);
		if (err != ESP_OK) {
			ESP_LOGE(TAG, "Skin asset load failed: %s", esp_err_to_name(err));
			snprintf(boot_error, sizeof(boot_error), "Skin '%s' failed to load\n(%s)", boot_name, esp_err_to_name(err));
		}
	}

	static dash_ctx_t ctx;
	ctx = (dash_ctx_t){.skin = &skin, .render = &render, .backlight_on = true};

	// 4. Start display and turn off backlight
	ESP_LOGI(TAG, "Initializing RGB LCD...");
	esp_lcd_panel_handle_t panel_handle = waveshare_esp32_s3_rgb_lcd_init();
	wavesahre_rgb_lcd_bl_off();

	// 5. Initialize LVGL
	ESP_LOGI(TAG, "Initializing LVGL...");
	ESP_ERROR_CHECK(lvgl_port_init(panel_handle, NULL));

	// 6. Hold lock so the LVGL task can't flush empty frames while we build
	lvgl_port_lock(-1);

	if (skin.desc) {
		if (skin_engine_build_ui(&skin) != ESP_OK) {
			ESP_LOGE(TAG, "Skin UI build failed");
			snprintf(boot_error, sizeof(boot_error), "Skin '%s' failed to build", boot_name);
		}
	}
	/* Nothing on screen otherwise: the panel would come up blank with no hint
	 * why. A later SET_SKIN / RELOAD_SKIN can still recover from here. */
	if (!skin.loaded) {
		skin_engine_show_error(&skin, boot_error[0] ? boot_error : "No skin loaded");
	}

	/* Binding/screen debug overlay — no-op unless CONFIG_RENDER_ENGINE_DEBUG
	 * is enabled (menuconfig → Component config → Render engine). Created
	 * here because it must run on the UI thread, under the LVGL lock. */
	render_debug_overlay_create(&render);

	// 7. Release lock — LVGL task starts rendering the skin UI
	lvgl_port_unlock();

	// 8. Let LVGL render 2+ full frames so both buffers are in sync,
	//    then resync DMA (clears any desync from PSRAM contention
	//    during the heavy first render) and turn on backlight.
	vTaskDelay(pdMS_TO_TICKS(200));
	waveshare_rgb_lcd_restart();
	set_backlight(ctx.backlight_on);

	ESP_LOGI(TAG, "Render engine: %zu binding(s) registered", render.count);
	render_engine_dump_bindings(&render);
	ESP_LOGI(TAG, "Initialization complete — entering render loop");

	/* Pinned to Core 1, alongside the LVGL task. app_main runs on Core 0, so the
	 * RGB panel's bounce-buffer refill ISR is registered there too; that ISR has
	 * a hard per-block deadline and starving it produces torn scanlines. Keeping
	 * the UART parser off Core 0 leaves that core to the refill and the render
	 * loop. */
	xTaskCreatePinnedToCore(uart_task, "uart_rx", UART_TASK_STACK_SIZE, NULL, 5, NULL, 1);

	/* Core 0, where the loop always ran (see the uart_task comment above).
	 * app_main returns right after, and its task — small stack — is deleted. */
	if (xTaskCreatePinnedToCore(render_task, "render", RENDER_TASK_STACK_SIZE, &ctx, RENDER_TASK_PRIORITY, NULL,
								RENDER_TASK_CORE) != pdPASS) {
		ESP_LOGE(TAG, "Failed to create render task");
		abort();
	}
}

/* Drain system commands, push telemetry into the bindings, and resync the
 * panel after a skin switch — forever. @p arg is app_main's static dash_ctx_t. */
static void render_task(void *arg) {
	dash_ctx_t *ctx = (dash_ctx_t *)arg;

	while (1) {
		lvgl_port_lock(-1);
		/* Drain before the poll so a SET_SCREEN in this window is reflected by
		 * the same frame. `while`, not `if`: the FIFO exists precisely so two
		 * commands arriving inside one 30 ms window both execute, in order. */
		telemetry_command_t cmd;
		while (telemetry_consumer_take_command(&cmd)) {
			dispatch_system_command(&cmd, ctx);
		}
		render_engine_poll_telemetry(ctx->render);
		lvgl_port_unlock();

		/* After a skin switch: the same settle-and-resync as boot step 8, and
		 * only now, with the lock released, can LVGL render the new skin into
		 * both buffers. Once per iteration however many switches were drained.
		 * The backlight comes back only if the host had not turned it off. */
		if (ctx->resync_pending) {
			vTaskDelay(pdMS_TO_TICKS(200));
			waveshare_rgb_lcd_restart();
			ctx->resync_pending = false;
			set_backlight(ctx->backlight_on);
		}

		/* Chosen when the panel refreshed at ~33.7 Hz (~29.7 ms): polling faster
		 * than the panel only burns PSRAM bandwidth the LCD DMA needs, with no
		 * visible gain. The pixel clock is now 20 MHz (~21.8 Hz, ~46 ms per
		 * frame, see rgb_lcd_port.h); 30 ms is kept so a value never waits more
		 * than one poll before it can reach the next frame. */
		vTaskDelay(pdMS_TO_TICKS(30));
	}
}
