cmake_minimum_required(VERSION 3.24)

project(telemetry_exporter CXX)

if(NOT WIN32)
    message(FATAL_ERROR "telemetry_exporter is a Windows-only project.")
endif()

set(EXPORTER_ROOT ${CMAKE_CURRENT_SOURCE_DIR})

# Everything here links static. Set before cJSON: its option(BUILD_SHARED_LIBS
# ... ON) would otherwise put ON in the cache and turn every add_library()
# below into a DLL the exe needs next to it.
set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build the exporter's libraries as DLLs")

# cJSON, for the settings file (config/). Same version as tests/CMakeLists.txt,
# built static so nothing has to ship a DLL next to the exe.
include(FetchContent)
FetchContent_Declare(
    cjson
    GIT_REPOSITORY https://github.com/DaveGamble/cJSON.git
    GIT_TAG        v1.7.18
    GIT_SHALLOW    TRUE
)
set(ENABLE_CJSON_TEST OFF CACHE BOOL "" FORCE)
set(ENABLE_CJSON_UNINSTALL OFF CACHE BOOL "" FORCE)
set(ENABLE_TARGET_EXPORT OFF CACHE BOOL "" FORCE)
set(ENABLE_CUSTOM_COMPILER_FLAGS OFF CACHE BOOL "" FORCE)  # its flag set breaks MinGW builds
set(CJSON_OVERRIDE_BUILD_SHARED_LIBS ON CACHE BOOL "" FORCE)
set(CJSON_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
FetchContent_MakeAvailable(cjson)
unset(CMAKE_POLICY_VERSION_MINIMUM)

# After cJSON, so -Werror reaches only the targets declared below. Dear ImGui
# (gui/) is built with -w, so it has no warnings to promote.
option(WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
if(WARNINGS_AS_ERRORS)
    add_compile_options(-Werror)
endif()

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
add_subdirectory(platform)
add_subdirectory(input)
add_subdirectory(session)
add_subdirectory(config)

option(EXPORTER_BUILD_GUI "Build telemetry_exporter_gui (needs SDL2)" ON)
if(EXPORTER_BUILD_GUI)
    add_subdirectory(gui)
endif()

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
