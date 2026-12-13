# Dual-mode CMakeLists.txt for fw_update: the bulk-transfer state machine
# (TELEM_PKT_XFER_*) over injected sinks, with no ESP-IDF API beyond esp_err_t.
# - With ESP-IDF (IDF_PATH is defined): an IDF component. Only fw/main/ calls
#   esp_ota_*, through the sink it registers.
# - With desktop CMake: fw_update_core, which tests/fw_update/ drives with a
#   RAM fake sink.

if(DEFINED IDF_PATH)
    # ── ESP-IDF component mode ─────────────────────────────────────────────────
    idf_component_register(
        SRCS "fw_update.c" "fw_update_cert_sink.c" "xfer_sha256.c"
        INCLUDE_DIRS "include"
        REQUIRES protocol
    )
else()
    # ── Desktop CMake mode ─────────────────────────────────────────────────────
    cmake_minimum_required(VERSION 3.23)

    project(FwUpdate VERSION 1.0.0 LANGUAGES C)

    add_library(fw_update_core)
    add_library(SimRacing::FwUpdateCore ALIAS fw_update_core)

    target_sources(fw_update_core
        PRIVATE
            fw_update.c
            fw_update_cert_sink.c
            xfer_sha256.c
        PUBLIC
            FILE_SET HEADERS
            BASE_DIRS include
            FILES include/fw_update.h include/fw_update_cert_sink.h include/xfer_sha256.h
    )

    target_include_directories(fw_update_core
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:include>
    )

    # PUBLIC: fw_update.h includes telemetry_protocol.h, and esp_compat.h off-target.
    target_link_libraries(fw_update_core PUBLIC SimRacing::Protocol SimRacing::EspCompat)

    set_target_properties(fw_update_core PROPERTIES
        C_STANDARD 99
        VERSION ${PROJECT_VERSION}
    )
endif()
