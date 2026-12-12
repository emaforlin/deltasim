idf_component_register(
    SRCS "main.c" "host_link.c" "update_mode.c" "license_port.c" "license_selftest.c" "cert_store_nvs.c" "cert_store_test.c"
    INCLUDE_DIRS "."
    REQUIRES app_update esp_driver_uart protocol telemetry esp_timer rgb_lcd_port lvgl_port i2c io_extension render_engine skin_engine dash_app fw_update license nvs_flash cert_store fatfs sdmmc esp_driver_sdspi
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

# Test-only (#161): rewrites the certificate for 10 s at every boot, for the
# power-cut test. Its own build directory, never fw/build:
#   idf.py -B build-certtest -DFW_CERT_STORE_TEST=ON build
if(FW_CERT_STORE_TEST)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE FW_CERT_STORE_TEST)
endif()

# The #146 golden vectors as a C table, for the licence self-test below. Nothing calls it
# in a normal build, so the linker drops it. After idf_component_register on purpose:
# IDF's early requirements scan returns from that call and must not run this.
include("${CMAKE_CURRENT_LIST_DIR}/../../libs/license/vectors/license_vectors.cmake")
license_add_golden_vectors(${COMPONENT_LIB} "${CMAKE_CURRENT_LIST_DIR}/../../tests/license/golden-vectors.json")

# Bench-only (#162): run the golden vectors through mbedTLS at boot and log the result.
# Its own build directory, never fw/build:
#   idf.py -B build-license-selftest -DFW_LICENSE_SELFTEST=ON build
if(FW_LICENSE_SELFTEST)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE FW_LICENSE_SELFTEST)
endif()
