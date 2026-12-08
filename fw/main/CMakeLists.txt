idf_component_register(
    SRCS "main.c" "host_link.c" "update_mode.c"
    INCLUDE_DIRS "."
    REQUIRES app_update esp_driver_uart protocol telemetry esp_timer rgb_lcd_port lvgl_port i2c io_extension render_engine skin_engine dash_app fw_update fatfs sdmmc esp_driver_sdspi
    PRIV_REQUIRES sd
)

# The image descriptor the hosts read out of fw.bin (#157). Nothing in the firmware
# refers to it, so without this the linker drops it.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u fw_image_desc")

# Test-only (#121): an image whose self-test always fails, to exercise the
# rollback. Build it in its own directory, never in fw/build, where the CMake
# cache would keep it for every later build:
#   idf.py -B build-forcefail -DFW_SELFTEST_FORCE_FAIL=ON build
if(FW_SELFTEST_FORCE_FAIL)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE FW_SELFTEST_FORCE_FAIL)
endif()