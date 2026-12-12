# ==============================================================================
# SimRacing Dashboard - Monorepo CMake Configuration
# ==============================================================================
# Main CMakeLists.txt for the SimRacing Dashboard monorepo
# https://github.com/yourusername/SimRacing_Dash
# ==============================================================================

cmake_minimum_required(VERSION 3.23)

project(SimRacingDash
    VERSION 1.0.0
    DESCRIPTION "SimRacing Dashboard Monorepo"
    LANGUAGES C CXX
)

# ==============================================================================
# Project Options
# ==============================================================================
option(BUILD_SIMULATION "Build simulation project (needs SDL2; fetches LVGL)" ON)
option(BUILD_FIRMWARE "Build firmware project" OFF)
option(BUILD_SHARED_LIBS "Build shared libraries" OFF)
option(ENABLE_TESTING "Build and register the tests: tests/, plus the simulation's LVGL test" OFF)
option(WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(BUILD_TELEMETRY_EXPORTER "Build telemetry exporter (CLI and GUI on Windows only)" OFF)

# Before any add_subdirectory(): tests registered by subprojects only reach the
# root CTestTestfile when testing is already enabled here.
if(ENABLE_TESTING)
    enable_testing()
endif()

# ==============================================================================
# Global Project Configuration
# ==============================================================================
set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Uniform output directories for all targets
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

# ==============================================================================
# CMake Modules and Includes
# ==============================================================================
list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")

# Standard project settings (build types, colored output, etc.)
include(StandardProjectSettings)

# Compiler warnings configuration
include(CompilerWarnings)

# simracing_set_cxx20()
include(ProjectHelpers)

# Every FetchContent dependency, declared once; simracing_fetch() pulls them in.
include(Dependencies)

# Everything any enabled part needs, fetched here, before -Werror. The
# subdirectories ask again for what they use, which is then a no-op.
set(SIMRACING_DEPS "")
if(BUILD_SIMULATION)
    list(APPEND SIMRACING_DEPS lvgl cjson)
    # lv_conf.h lives in simulation/. Without this LVGL looks for it in
    # ${CMAKE_SOURCE_DIR}. FORCE: an older build tree caches it empty.
    set(LV_BUILD_CONF_DIR "${CMAKE_SOURCE_DIR}/simulation" CACHE PATH
        "Directory containing the simulation's lv_conf.h" FORCE)
endif()
if(ENABLE_TESTING)
    list(APPEND SIMRACING_DEPS cjson unity mbedtls)
endif()
if(BUILD_TELEMETRY_EXPORTER)
    list(APPEND SIMRACING_DEPS cjson)
endif()
list(REMOVE_DUPLICATES SIMRACING_DEPS)
if(SIMRACING_DEPS)
    simracing_fetch(${SIMRACING_DEPS})
endif()

# After the dependencies, so -Werror reaches only targets declared from here on.
if(WARNINGS_AS_ERRORS)
    add_compile_options(-Werror)
endif()

# ==============================================================================
# Projects / Applications
# ==============================================================================

if(BUILD_SIMULATION)
    # The portable libraries from libs/: protocol, esp_compat, telemetry,
    # render_engine and skin_engine.
    include(SharedLibraries)

    message(STATUS "Configuring simulation project...")
    add_subdirectory(simulation)
endif()

if(BUILD_FIRMWARE)
    message(STATUS "Configuring ESP-IDF firmware project...")
    message(WARNING "ESP-IDF projects must be built separately using 'idf.py build' in the fw/ directory")
    message(STATUS "To build firmware:")
    message(STATUS "  cd fw/")
    message(STATUS "  idf.py build")
    # Note: ESP-IDF projects use their own CMake system and cannot be added as subdirectory
    # add_subdirectory(fw)
endif()

if(BUILD_TELEMETRY_EXPORTER)
    # Off Windows only the portable libraries configure; the CLI and GUI need
    # <windows.h>.
    message(STATUS "Configuring telemetry exporter...")
    add_subdirectory(telemetry_exporter)
endif()

if(UNIX)
    add_subdirectory(tools)
endif()

# ==============================================================================
# Testing
# ==============================================================================

# Last, so tests/ can reuse the component and exporter targets declared above
# instead of declaring its own. It needs neither SDL2 nor LVGL, and stays
# configurable on its own (cmake -S tests).
if(ENABLE_TESTING)
    message(STATUS "Configuring tests...")
    add_subdirectory(tests)
endif()

# ==============================================================================
# Summary
# ==============================================================================
message(STATUS "")
message(STATUS "===========================================")
message(STATUS "SimRacing Dashboard Configuration Summary")
message(STATUS "===========================================")
message(STATUS "Build type:       ${CMAKE_BUILD_TYPE}")
message(STATUS "C Compiler:       ${CMAKE_C_COMPILER_ID} ${CMAKE_C_COMPILER_VERSION}")
message(STATUS "CXX Compiler:     ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
message(STATUS "")
message(STATUS "Projects:")
message(STATUS "  Simulation:     ${BUILD_SIMULATION}")
message(STATUS "  Firmware:       ${BUILD_FIRMWARE}")
message(STATUS "  Tel. Exporter:  ${BUILD_TELEMETRY_EXPORTER}")
message(STATUS "")
message(STATUS "Options:")
message(STATUS "  Testing:        ${ENABLE_TESTING}")
message(STATUS "  Shared libs:    ${BUILD_SHARED_LIBS}")
# The presets pass the environment's value, which is empty when it is unset.
if(WARNINGS_AS_ERRORS)
    message(STATUS "  Warnings=Errors: ON")
else()
    message(STATUS "  Warnings=Errors: OFF")
endif()
message(STATUS "===========================================")
message(STATUS "")
