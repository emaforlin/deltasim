#include "components/skin_engine/include/skin_engine.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_log_level.h"
#include "esp_private/esp_clk.h"
#include "i2c.h"
#include "io_extension.h"
#include "lvgl_port.h"
#include "render_engine.h"
#include "render_formatters.h"
#include "rgb_lcd_port.h"
#include "screens/ui_Bench1.h"
#include "sd.h"
#include "telemetry_consumer.h"
#include "telemetry_protocol.h"
#include "ui.h"
#include <dirent.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static const char *TAG = "MAIN";
static const char *UART_TASK_TAG = "UART_READ";
static const char *UI_TASK_TAG = "UI_UPDATE";

#define ECHO_UART_PORT_NUM UART_NUM_0 // Use a different UART port than UART0
#define UART_TASK_STACK_SIZE 4096
#define UI_TASK_STACK_SIZE 16384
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
	uart_set_pin(ECHO_UART_PORT_NUM, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE,
				 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);

	ESP_LOGI(UART_TASK_TAG, "UART task started");

	uint32_t packets_ok = 0;
	uint32_t packets_crc_fail = 0;
	uint32_t last_stats_time = 0;

	while (1) {
		// Read data from the UART
		int n = uart_read_bytes(ECHO_UART_PORT_NUM, buffer,
								(SERIAL_BUF_SIZE - 1), 20 / portTICK_PERIOD_MS);

		if (n > 0) {
			for (int i = 0; i < n; i++) {
				telemetry_status_t status =
					telemetry_consumer_feed_byte(buffer[i]);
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
			ESP_LOGI(
				UART_TASK_TAG, "Stats: OK=%lu, CRC_FAIL=%lu (%.1f%% success)",
				packets_ok, packets_crc_fail,
				packets_ok > 0
					? (100.0f * packets_ok / (packets_ok + packets_crc_fail))
					: 0.0f);
			last_stats_time = now;
		}

		// Yield to allow IDLE task to run and reset watchdog
		vTaskDelay(pdMS_TO_TICKS(1));
	}
	// Free the buffer and uninstall driver if the task ends (e.g., via a
	// condition)
	free(buffer);
	uart_driver_delete(ECHO_UART_PORT_NUM);
}

void ui_task(void *pvParameters) {
	render_engine_t engine;
	render_engine_init(&engine);

	skin_engine_t skin;
	skin_engine_init(&skin, &engine, "/sdcard/skins/mvp");

	if (skin_engine_load(&skin) != ESP_OK) {
		ESP_LOGE(UI_TASK_TAG, "Skin load failed; no fallback implemented");
		// skin_engine_fallback(&skin);
	}

	// FreeRTOS tasks must never return. Deleting self after init work is done.
	vTaskDelete(NULL);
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
		if (strcmp(entry->d_name, ".") == 0 ||
			strcmp(entry->d_name, "..") == 0) {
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
				ESP_LOGI(TAG, "FILE: %s (%ld bytes)", full_path,
						 entry_stat.st_size);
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

	// // 1. Initialize telemetry consumer
	// ESP_LOGI(TAG, "Initializing telemetry consumer...");
	// telemetry_consumer_init();

	// 2. Initialize hardware peripherals
	ESP_LOGI(TAG, "Initializing I2C and IO expander...");
	DEV_I2C_Init();
	IO_EXTENSION_Init();

	// 3. Reset LCD and touch via IO expander before panel init
	ESP_LOGI(TAG, "Resetting LCD and touch controller...");
	IO_EXTENSION_Output(IO_EXTENSION_IO_3, 0); // LCD reset assert
	IO_EXTENSION_Output(IO_EXTENSION_IO_1, 0); // Touch reset assert
	vTaskDelay(pdMS_TO_TICKS(20));
	IO_EXTENSION_Output(IO_EXTENSION_IO_3, 1); // LCD reset de-assert
	IO_EXTENSION_Output(IO_EXTENSION_IO_1, 1); // Touch reset de-assert
	vTaskDelay(pdMS_TO_TICKS(100));

	ESP_LOGI(TAG, "Initializing SD card...");
	if (sd_mmc_init() != ESP_OK) {
		ESP_LOGW(TAG, "SD card not available; will use fallback skin");
		sd_print_directory("/sdcard");
	} else {
		ESP_LOGI(TAG, "SD card initialized");
		sd_print_directory("/sdcard");
	}

	// 4. Initialize display hardware
	ESP_LOGI(TAG, "Initializing RGB LCD...");
	esp_lcd_panel_handle_t panel_handle = waveshare_esp32_s3_rgb_lcd_init();
	wavesahre_rgb_lcd_bl_on();

	// 4. Initialize LVGL
	ESP_LOGI(TAG, "Initializing LVGL...");
	ESP_ERROR_CHECK(lvgl_port_init(panel_handle, NULL));

	// Small delay to ensure everything is stable
	vTaskDelay(pdMS_TO_TICKS(100));

	// 5. Create tasks
	// ESP_LOGI(TAG, "Creating UART task (Core 0, Priority 10)...");
	// xTaskCreatePinnedToCore(uart_task, "uart_task", UART_TASK_STACK_SIZE,
	// NULL, 						10, NULL, 0);

	ESP_LOGI(TAG, "Creating UI task (Core 1, Priority 5)...");
	xTaskCreatePinnedToCore(ui_task, "ui_task", UI_TASK_STACK_SIZE, NULL, 5,
							NULL, 1);

	ESP_LOGI(TAG, "Initialization complete!");

	vTaskDelay(portMAX_DELAY);
}
