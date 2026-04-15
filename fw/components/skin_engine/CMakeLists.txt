# Dual-mode CMakeLists.txt for the skin_engine component.
#
#  - ESP-IDF mode  (IDF_PATH defined): full component with LVGL + cjson.
#  - Desktop CMake (simulation / host tests): registers only the pure-C
#    sub-modules (skin_color, skin_assets, skin_binding, skin_parser) so
#    that host unit-test builds can link against them without needing LVGL.

if(DEFINED IDF_PATH)
    # ── ESP-IDF component mode ────────────────────────────────────────────
    idf_component_register(
        SRCS
            "src/skin_color.c"
            "src/skin_assets.c"
            "src/skin_binding.c"
            "src/skin_parser.c"
            "src/skin_builder.c"
            "src/skin_engine.c"
        INCLUDE_DIRS
            "include"
        REQUIRES
            render_engine
            telemetry
            lvgl
            cjson
            common_ui_wrapper
            sd
            esp_common
            log
    )
else()
    # ── Desktop CMake mode (simulation / unit-test build) ─────────────────
    cmake_minimum_required(VERSION 3.23)
    project(SkinEngine VERSION 1.0.0 LANGUAGES C)

    # Pure-C sub-modules only — no LVGL, no ESP-IDF.
    add_library(skin_engine_core)
    add_library(SimRacing::SkinEngineCore ALIAS skin_engine_core)

    target_sources(skin_engine_core
        PRIVATE
            src/skin_color.c
            src/skin_assets.c
            src/skin_binding.c
            src/skin_parser.c
    )

    target_include_directories(skin_engine_core
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:include>
    )

    # render_engine and telemetry headers (needed by skin_binding.h)
    target_include_directories(skin_engine_core
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../../components/render_engine/include>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../../components/telemetry>
    )

    # cJSON: in desktop builds it is fetched by ExternalDependencies.cmake
    # or by the test CMakeLists.  We use target_link_libraries with the
    # cjson target if it exists; otherwise callers must provide the path.
    if(TARGET cjson)
        target_link_libraries(skin_engine_core PUBLIC cjson)
    endif()

    set_target_properties(skin_engine_core PROPERTIES C_STANDARD 99)
endif()
