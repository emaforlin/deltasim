idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES common_ui_wrapper telemetry esp_timer rgb_lcd_port lvgl_port i2c io_extension render_engine fatfs sdmmc esp_driver_sdspi
    PRIV_REQUIRES sd
)