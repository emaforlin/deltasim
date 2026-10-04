cmake_minimum_required(VERSION 3.24)

project(telemetry_exporter CXX)

if(NOT WIN32)
    message(FATAL_ERROR "telemetry_exporter is a Windows-only project.")
endif()

set(EXPORTER_ROOT ${CMAKE_CURRENT_SOURCE_DIR})

# telemetry_protocol — header-only, shared with firmware.
# The canonical header lives in fw/components/telemetry/; no local copy.
add_library(telemetry_protocol INTERFACE)
target_include_directories(telemetry_protocol
    INTERFACE "${EXPORTER_ROOT}/../fw/components/telemetry"
)

add_subdirectory(core)
add_subdirectory(utils)
add_subdirectory(game_provider)
add_subdirectory(telemetry_provider)
add_subdirectory(acc_provider)
add_subdirectory(iracing_provider)
add_subdirectory(serial)
add_subdirectory(recorder)
add_subdirectory(telemetry_packer)
add_subdirectory(console)
add_subdirectory(input)
add_subdirectory(session)

add_executable(telemetry_exporter
    main.cpp
)

set_target_properties(telemetry_exporter PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

# iracing_provider for --dump-vars; the rest comes through session.
target_link_libraries(telemetry_exporter
    PRIVATE
    session
    iracing_provider
    core
    console
    input
)
