cmake_minimum_required(VERSION 3.24)

# C for libs/fw_update (io/xfer/ hashes the image with its xfer_sha256).
project(telemetry_exporter C CXX)

set(EXPORTER_ROOT ${CMAKE_CURRENT_SOURCE_DIR})

include(${EXPORTER_ROOT}/../cmake/Dependencies.cmake)
include(${EXPORTER_ROOT}/../cmake/ProjectHelpers.cmake)

# The CLI, the GUI and everything under them that needs <windows.h>: io/serial/,
# app/platform/, providers/acc/, providers/iracing/, input_bindings.cpp,
# pipeline/ and app/session/. Off, only the portable libraries configure —
# what tests/ links, on any host.
option(EXPORTER_BUILD_APPS "Build telemetry_exporter and telemetry_exporter_gui (Windows only)" ${WIN32})
if(EXPORTER_BUILD_APPS AND NOT WIN32)
    message(FATAL_ERROR "EXPORTER_BUILD_APPS needs Windows: the CLI and GUI use <windows.h>.")
endif()

# cJSON, for the settings file (app/config/), built static so nothing has to ship
# a DLL next to the exe. Mbed TLS, sources only, for app/update/.
simracing_fetch(cjson mbedtls)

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
# SimRacing::FwUpdateCore — libs/fw_update, for its SHA-256 (io/xfer/): the code
# the dash checks the image with. It needs esp_compat.h off-target.
if(NOT TARGET SimRacing::EspCompat)
    add_subdirectory("${EXPORTER_ROOT}/../libs/esp_compat" libs/esp_compat)
endif()
if(NOT TARGET SimRacing::FwUpdateCore)
    add_subdirectory("${EXPORTER_ROOT}/../libs/fw_update" libs/fw_update)
endif()

# The leaf directories are added one by one rather than through a CMakeLists in
# each group, because every group straddles the portable/Windows split below:
# io/ has portable recorder and packer but Windows-only serial, and app/ has
# portable console, config and input_names but Windows-only session, platform
# and input. Listing the leaves here keeps that split readable in one place.

# Portable: any host.
add_subdirectory(common)
add_subdirectory(providers/common)
add_subdirectory(providers/acc)
add_subdirectory(providers/iracing)
add_subdirectory(io/recorder)
add_subdirectory(io/packer)
add_subdirectory(io/serial)  # dash_stream_reader here; serial itself only with the apps
add_subdirectory(io/replay)
add_subdirectory(io/xfer)
add_subdirectory(app/console)
add_subdirectory(app/dash)
add_subdirectory(app/input)
add_subdirectory(app/config)
add_subdirectory(app/update)
add_subdirectory(gui)
add_subdirectory(app/ipc)

if(NOT EXPORTER_BUILD_APPS)
    return()
endif()

# Windows only.
add_subdirectory(app/platform)
add_subdirectory(pipeline)
add_subdirectory(app/session)

add_executable(telemetry_exporter
    main.cpp
    app/ipc/ipc_main.h app/ipc/ipc_main.cpp  # --ipc (#230)
)

simracing_set_cxx20(telemetry_exporter)

# iracing_provider for --dump-vars; the rest comes through session.
target_link_libraries(telemetry_exporter
    PRIVATE
    session
    iracing_provider
    common
    console
    input
    ipc
    platform
)

# Fully static, MinGW runtime included, like the GUI: the exe the CI uploads
# runs on a machine without MinGW on PATH.
target_link_options(telemetry_exporter PRIVATE -static)
