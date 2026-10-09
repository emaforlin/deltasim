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
option(BUILD_SIMULATION "Build simulation project" ON)
option(BUILD_FIRMWARE "Build firmware project" OFF)
option(BUILD_SHARED_LIBS "Build shared libraries" OFF)
option(ENABLE_TESTING "Enable testing" OFF)
option(WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(BUILD_TELEMETRY_EXPORTER "Build telemetry exporter (Windows only)" OFF)

# Before any add_subdirectory(): tests registered by subprojects (the
# simulation's LVGL integration tests) only reach the root CTestTestfile when
# testing is already enabled here.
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

# External dependencies (LVGL, FreeRTOS) via FetchContent
include(ExternalDependencies)

# After the dependencies, so -Werror reaches only targets declared from here on.
if(WARNINGS_AS_ERRORS)
    add_compile_options(-Werror)
endif()

# ==============================================================================
# Shared Libraries
# ==============================================================================
# Build shared libraries (telemetry) sourced from fw/components/.
# Libraries depend on external dependencies loaded above.
include(SharedLibraries)

# ==============================================================================
# Projects / Applications
# ==============================================================================

if(BUILD_SIMULATION)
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
    if(WIN32)
        message(STATUS "Configuring telemetry exporter...")
        add_subdirectory(telemetry_exporter)
    else()
        message(WARNING "Telemetry exporter is a Windows-only project")
        message(STATUS "  Build standalone on Windows: cmake -S telemetry_exporter -B build-exporter")
    endif()
endif()

if(UNIX)
    add_subdirectory(tools)
endif()

# ==============================================================================
# Testing
# ==============================================================================

if(ENABLE_TESTING)
    message(STATUS "Testing enabled")
    # Unit tests are built as an independent project to avoid pulling in LVGL.
    # Run: make test   (or: cmake -B build-test tests/ && cmake --build build-test)
    message(STATUS "  Run 'make test' to configure and execute the host unit tests.")
    # Tests that need a real LVGL are registered by the simulation instead.
    message(STATUS "  Run 'ctest --test-dir build' for the LVGL integration tests.")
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
message(STATUS "  Warnings=Errors: ${WARNINGS_AS_ERRORS}")
message(STATUS "===========================================")
message(STATUS "")
