# Dual-mode CMakeLists.txt for preflight_core: the verdict, the result line and
# the test pattern of the preflight image (#166). No ESP-IDF include, so the
# host tests build it.
# - With ESP-IDF (IDF_PATH is defined): an IDF component of fw/preflight/.
# - With desktop CMake: a static library, which tests/preflight/ links.

if(DEFINED IDF_PATH)
    idf_component_register(
        SRCS "preflight_report.c" "preflight_pattern.c"
        INCLUDE_DIRS "include"
    )
else()
    cmake_minimum_required(VERSION 3.23)

    project(PreflightCore VERSION 1.0.0 LANGUAGES C)

    add_library(preflight_core STATIC preflight_report.c preflight_pattern.c)
    add_library(SimRacing::PreflightCore ALIAS preflight_core)

    target_include_directories(preflight_core
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    )

    set_target_properties(preflight_core PROPERTIES C_STANDARD 99)
endif()
