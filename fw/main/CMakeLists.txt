idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES app_update telemetry esp_timer rgb_lcd_port lvgl_port i2c io_extension render_engine skin_engine dash_app fatfs sdmmc esp_driver_sdspi
    PRIV_REQUIRES sd
)