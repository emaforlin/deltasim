idf_component_register(SRCS "main.c"
                       REQUIRES preflight_core rgb_lcd_port io_extension i2c gpio esp_psram spi_flash)
