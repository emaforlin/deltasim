#include <stdio.h>
#include "esp_log.h"
#include "i2c.h"
#include "io_extension.h"
#include "rgb_lcd_port.h"
#include "lvgl_port.h"
#include "ui.h"
#include "telemetry_consumer.h"
#include "telemetry_protocol.h"

static const char *TAG = "main";

void app_main(void)
{
    // Initialize I2C bus and IO expander first (required by backlight and touch)
    DEV_I2C_Init();
    IO_EXTENSION_Init();

    // Initialize the Waveshare ESP32-S3 RGB LCD hardware
    esp_lcd_panel_handle_t panel_handle = waveshare_esp32_s3_rgb_lcd_init();

    // Turn on the LCD backlight via the IO expander
    wavesahre_rgb_lcd_bl_on();

    // Initialize LVGL (calls lv_init() internally)
    ESP_ERROR_CHECK(lvgl_port_init(panel_handle, NULL));

    ESP_LOGI(TAG, "Rendering common_ui");

    // Lock the LVGL mutex before calling any LVGL API
    if (lvgl_port_lock(-1))
    {
        ui_init();
        lvgl_port_unlock();
    }
}
