cmake_minimum_required(VERSION 3.24)

project(telemetry_exporter CXX)

set(EXPORTER_ROOT ${CMAKE_CURRENT_SOURCE_DIR})

include(${EXPORTER_ROOT}/../cmake/Dependencies.cmake)
include(${EXPORTER_ROOT}/../cmake/ProjectHelpers.cmake)

# The CLI, the GUI and everything under them that needs <windows.h>: serial/,
# platform/, utils/, acc_provider/, iracing_provider/, input_bindings.cpp,
# telemetry_provider/ and session/. Off, only the portable libraries configure —
# what tests/ links, on any host.
option(EXPORTER_BUILD_APPS "Build telemetry_exporter and telemetry_exporter_gui (Windows only)" ${WIN32})
if(EXPORTER_BUILD_APPS AND NOT WIN32)
    message(FATAL_ERROR "EXPORTER_BUILD_APPS needs Windows: the CLI and GUI use <windows.h>.")
endif()

# cJSON, for the settings file (config/), built static so nothing has to ship
# a DLL next to the exe.
simracing_fetch(cjson)

# Threads::Threads, for std::thread and std::jthread off Windows.
find_package(Threads REQUIRED)

# After cJSON, so -Werror reaches only the targets declared below. Dear ImGui
# (gui/) is built with -w, so it has no warnings to promote.
option(WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
if(WARNINGS_AS_ERRORS)
    add_compile_options(-Werror)
endif()

# SimRacing::Protocol — telemetry_protocol.h, header-only, the same one the
# firmware builds against (libs/protocol/; no local copy). Under the root it
# may already exist.
if(NOT TARGET SimRacing::Protocol)
    add_subdirectory("${EXPORTER_ROOT}/../libs/protocol" libs/protocol)
endif()

# Portable: any host.
add_subdirectory(core)
add_subdirectory(game_provider)
add_subdirectory(iracing_provider)
add_subdirectory(recorder)
add_subdirectory(telemetry_packer)
add_subdirectory(console)
add_subdirectory(input)
add_subdirectory(config)
add_subdirectory(gui)

if(NOT EXPORTER_BUILD_APPS)
    return()
endif()

# Windows only.
add_subdirectory(utils)
add_subdirectory(acc_provider)
add_subdirectory(serial)
add_subdirectory(platform)
add_subdirectory(telemetry_provider)
add_subdirectory(session)

add_executable(telemetry_exporter
    main.cpp
)

simracing_set_cxx20(telemetry_exporter)

# iracing_provider for --dump-vars; the rest comes through session.
target_link_libraries(telemetry_exporter
    PRIVATE
    session
    iracing_provider
    core
    console
    input
)
