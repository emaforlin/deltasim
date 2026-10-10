# Dual-mode CMakeLists.txt for the telemetry library.
# - When built with ESP-IDF (IDF_PATH is defined): registers as an IDF component.
# - When built with desktop CMake (simulation): creates a standard CMake library target.

if(DEFINED IDF_PATH)
    # ── ESP-IDF component mode ─────────────────────────────────────────────────
    idf_component_register(
        SRCS "telemetry_consumer.c"
        INCLUDE_DIRS "."
        REQUIRES protocol
    )
else()
    # ── Desktop CMake mode (simulation) ────────────────────────────────────────
    cmake_minimum_required(VERSION 3.23)

    project(Telemetry VERSION 1.0.0 LANGUAGES C)

    add_library(telemetry)
    add_library(SimRacing::Telemetry ALIAS telemetry)

    target_sources(telemetry
        PRIVATE
            telemetry_consumer.c
        PUBLIC
            FILE_SET HEADERS
            FILES telemetry_consumer.h
    )

    target_include_directories(telemetry
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
            $<INSTALL_INTERFACE:include>
    )

    # PUBLIC: telemetry_consumer.h includes telemetry_protocol.h.
    # pthread for the POSIX mutex used in desktop/simulation builds.
    target_link_libraries(telemetry PUBLIC SimRacing::Protocol pthread)

    set_target_properties(telemetry PROPERTIES
        C_STANDARD 99
        VERSION ${PROJECT_VERSION}
    )
endif()
