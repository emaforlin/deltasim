#include "components/skin_engine/include/skin_engine.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_log_level.h"
#include "esp_private/esp_clk.h"
#include "i2c.h"
#include "io_extension.h"
#include "lvgl_port.h"
#include "render_debug.h"
#include "render_engine.h"
#include "render_formatters.h"
#include "rgb_lcd_port.h"
#include "sd.h"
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

	static skin_engine_t skin;
	skin_engine_init(&skin, &render, "/sdcard/skins/test_skin");

	if (sd_ok) {
		if (skin_engine_load_assets(&skin) != ESP_OK) {
			ESP_LOGE(TAG, "Skin asset load failed");
		}
	}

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
		}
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
	wavesahre_rgb_lcd_bl_on();

	ESP_LOGI(TAG, "Render engine: %zu binding(s) registered", render.count);
	render_engine_dump_bindings(&render);
	ESP_LOGI(TAG, "Initialization complete — entering render loop");

	/* Pinned to Core 1, alongside the LVGL task. app_main runs on Core 0, so the
	 * RGB panel's bounce-buffer refill ISR is registered there too; that ISR has
	 * a hard per-block deadline and starving it produces torn scanlines. Keeping
	 * the UART parser off Core 0 leaves that core to the refill and this loop. */
	xTaskCreatePinnedToCore(uart_task, "uart_rx", UART_TASK_STACK_SIZE, NULL, 5, NULL, 1);

	while (1) {
		lvgl_port_lock(-1);
		render_engine_poll_telemetry(&render);
		lvgl_port_unlock();
		/* The panel refreshes at ~33.7 Hz (~29.7 ms); polling faster than that
		 * only burns PSRAM bandwidth the LCD DMA needs, with no visible gain. */
		vTaskDelay(pdMS_TO_TICKS(30));
	}
}
