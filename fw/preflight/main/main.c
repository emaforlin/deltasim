/* Preflight image (#166): checks that the board is the supported one, shows a test
 * pattern with a code, and reports the result on the serial port. It changes nothing
 * permanent and never reboots by itself. See docs/architecture/preflight-image.md.
 *
 * Order matters: the board drivers abort when a part is missing (ESP_ERROR_CHECK on every
 * transfer, and on the panel's creation), so every part is probed first, the IO expander
 * is touched only when it answered, and the panel starts only when everything passed. */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_flash.h"
#include "esp_log.h"
#include "esp_psram.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "gpio.h"
#include "i2c.h"
#include "io_extension.h"
#include "preflight_pattern.h"
#include "preflight_report.h"
#include "rgb_lcd_port.h"

/* rgb_lcd_port.c defines a global TAG: this one must be static. */
static const char *TAG = "preflight";

#define PROBE_TIMEOUT_MS 50
#define IO_EXPANDER_ADDR 0x24
#define OTHER_EXPANDER_ADDR 0x38 /* the CH422G of Waveshare's 800x480 boards */
#define GT911_ADDR_A 0x5D
#define GT911_ADDR_B 0x14
#define GT911_REG_PRODUCT_ID 0x8140
#define GT911_REG_RESOLUTION 0x8048
#define GT911_TIMEOUT_MS 100
#define REPORT_PERIOD_MS 2000

static bool probe(i2c_master_bus_handle_t bus, uint8_t addr)
{
	const esp_err_t err = i2c_master_probe(bus, addr, PROBE_TIMEOUT_MS);
	ESP_LOGI(TAG, "probe 0x%02X: %s", addr, esp_err_to_name(err));
	return err == ESP_OK;
}

static uint32_t read_flash_bytes(void)
{
	uint32_t size = 0;
	/* The physical size, not esp_flash_get_size(), which returns the header's 2 MB. */
	const esp_err_t err = esp_flash_get_physical_size(NULL, &size);
	if (err != ESP_OK) {
		ESP_LOGW(TAG, "flash size: %s", esp_err_to_name(err));
		return 0;
	}
	return size;
}

/* Reads `len` bytes at a GT911 register, which goes out high byte first. */
static esp_err_t gt911_read(i2c_master_dev_handle_t dev, uint16_t reg, uint8_t *out, size_t len)
{
	const uint8_t addr[2] = {(uint8_t)(reg >> 8), (uint8_t)(reg & 0xFF)};
	return i2c_master_transmit_receive(dev, addr, sizeof(addr), out, len, GT911_TIMEOUT_MS);
}

/* True when a GT911 answers with its product id; fills the resolution it is configured for. */
static bool read_touch(i2c_master_bus_handle_t bus, uint16_t *w, uint16_t *h)
{
	uint8_t addr = 0;
	if (probe(bus, GT911_ADDR_A)) {
		addr = GT911_ADDR_A;
	} else if (probe(bus, GT911_ADDR_B)) {
		addr = GT911_ADDR_B;
	} else {
		return false;
	}

	i2c_master_dev_handle_t dev = NULL;
	const i2c_device_config_t cfg = {
		.dev_addr_length = I2C_ADDR_BIT_LEN_7,
		.device_address = addr,
		.scl_speed_hz = EXAMPLE_I2C_MASTER_FREQUENCY,
	};
	esp_err_t err = i2c_master_bus_add_device(bus, &cfg, &dev);
	if (err != ESP_OK) {
		ESP_LOGW(TAG, "GT911 add device: %s", esp_err_to_name(err));
		return false;
	}

	uint8_t id[3] = {0};
	uint8_t res[4] = {0};
	bool ok = false;
	err = gt911_read(dev, GT911_REG_PRODUCT_ID, id, sizeof(id));
	if (err != ESP_OK) {
		ESP_LOGW(TAG, "GT911 product id: %s", esp_err_to_name(err));
	} else {
		ESP_LOGI(TAG, "GT911 product id bytes: %02X %02X %02X", id[0], id[1], id[2]);
		if (memcmp(id, "911", 3) == 0) {
			err = gt911_read(dev, GT911_REG_RESOLUTION, res, sizeof(res));
			if (err != ESP_OK) {
				ESP_LOGW(TAG, "GT911 resolution: %s", esp_err_to_name(err));
			} else {
				*w = (uint16_t)(res[0] | (res[1] << 8));
				*h = (uint16_t)(res[2] | (res[3] << 8));
				ESP_LOGI(TAG, "GT911 resolution: %ux%u", (unsigned)*w, (unsigned)*h);
				ok = true;
			}
		}
	}
	i2c_master_bus_rm_device(dev);
	return ok;
}

/* Only on an expander that answered. The first IO_EXTENSION_Output() sets every other pin
 * high (the cached value starts at 0xFF), backlight and USB/CAN switch included: hence IO5
 * low first, which selects USB and keeps the native USB port connected, and the backlight
 * off before the reset pulse. */
static void reset_panel_and_touch(void)
{
	IO_EXTENSION_Init();
	IO_EXTENSION_Output(IO_EXTENSION_IO_5, 0);
	wavesahre_rgb_lcd_bl_off();
	IO_EXTENSION_Output(IO_EXTENSION_IO_3, 0);
	IO_EXTENSION_Output(IO_EXTENSION_IO_1, 0);
	vTaskDelay(pdMS_TO_TICKS(20));
	IO_EXTENSION_Output(IO_EXTENSION_IO_3, 1);
	IO_EXTENSION_Output(IO_EXTENSION_IO_1, 1);
	vTaskDelay(pdMS_TO_TICKS(200));
}

/* Draws with the backlight off, waits, restarts the scan, then lights the panel: the panel
 * streams from PSRAM all the time, and a full frame drawn under it can desynchronise it. */
static void show_pattern(uint16_t code)
{
	void *fb0 = NULL;
	void *fb1 = NULL;

	waveshare_esp32_s3_rgb_lcd_init();
	waveshare_get_frame_buffer(&fb0, &fb1);
	/* Only fb0 is ever scanned out: nothing calls draw_bitmap. */
	preflight_pattern_draw((uint16_t *)fb0, code);
	vTaskDelay(pdMS_TO_TICKS(200));
	waveshare_rgb_lcd_restart();
	wavesahre_rgb_lcd_bl_on();
}

void app_main(void)
{
	preflight_facts_t facts = {0};

	facts.flash_bytes = read_flash_bytes();
	facts.psram_bytes = esp_psram_is_initialized() ? (uint32_t)esp_psram_get_size() : 0;
	ESP_LOGI(TAG, "flash %u bytes, psram %u bytes", (unsigned)facts.flash_bytes, (unsigned)facts.psram_bytes);

	DEV_I2C_Port port = DEV_I2C_Init();
	if (probe(port.bus, IO_EXPANDER_ADDR)) {
		facts.expander = probe(port.bus, OTHER_EXPANDER_ADDR) ? PREFLIGHT_EXPANDER_OTHER : PREFLIGHT_EXPANDER_OK;
	}
	if (facts.expander == PREFLIGHT_EXPANDER_OK) {
		reset_panel_and_touch();
	}

	/* Whatever the expander said: the verdict names every part that is missing. */
	facts.touch = read_touch(port.bus, &facts.panel_w, &facts.panel_h);

	if (preflight_failures(&facts) == 0) {
		facts.code = (uint16_t)(1000 + esp_random() % 9000);
		show_pattern(facts.code);
	}

	char line[PREFLIGHT_LINE_MAX];
	if (preflight_format_line(&facts, line, sizeof(line)) < 0) {
		ESP_LOGE(TAG, "result line does not fit");
		return;
	}

	/* printf, not ESP_LOGx: the one exception to "never printf". A log prefix would become
	 * part of the line's contract with its reader. The leading newline ends any log text
	 * left unfinished. The line repeats because the reader opens the port after the reset. */
	for (;;) {
		printf("\n%s\n", line);
		fflush(stdout);
		vTaskDelay(pdMS_TO_TICKS(REPORT_PERIOD_MS));
	}
}
