# ==============================================================================
# tests/CMakeLists.txt
# ==============================================================================
# Host-side unit tests for the skin_engine pure-C sub-modules:
#   - skin_parser  (skin.json → skin_desc_t)
#   - skin_catalog (skin names, paths, .active persistence, boot selection)
#
# Run with:
#   cmake -B build -DENABLE_TESTING=ON
#   cmake --build build
#   ctest --test-dir build --output-on-failure
# ==============================================================================

cmake_minimum_required(VERSION 3.23)
# CXX is needed by the telemetry_exporter tests below; everything else is C.
project(SkinEngineTests C CXX)

enable_testing()

# ==============================================================================
# Unity test framework
# ==============================================================================
include(FetchContent)

FetchContent_Declare(
    unity
    GIT_REPOSITORY https://github.com/ThrowTheSwitch/Unity.git
    GIT_TAG        v2.6.0
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(unity)

# ==============================================================================
# cJSON (for skin_parser tests)
# ==============================================================================
FetchContent_Declare(
    cjson
    GIT_REPOSITORY https://github.com/DaveGamble/cJSON.git
    GIT_TAG        v1.7.18
    GIT_SHALLOW    TRUE
)
# Disable cJSON tests and install to avoid polluting the build
set(ENABLE_CJSON_TEST OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_AND_STATIC_LIBS OFF CACHE BOOL "" FORCE)
# Static: a shared cJSON leaves the test exes needing its DLL on PATH on
# Windows (they fail with 0xc0000135 otherwise).
set(CJSON_OVERRIDE_BUILD_SHARED_LIBS ON CACHE BOOL "" FORCE)
set(CJSON_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
FetchContent_MakeAvailable(cjson)
unset(CMAKE_POLICY_VERSION_MINIMUM)

# After Unity and cJSON, so -Werror reaches only the targets declared below.
option(WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
if(WARNINGS_AS_ERRORS)
    add_compile_options(-Werror)
endif()

# ==============================================================================
# skin_engine_core — the pure-C modules under test
# ==============================================================================
set(SKIN_ENGINE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../fw/components/skin_engine")
set(RENDER_ENGINE_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/../fw/components/render_engine/include")
set(TELEMETRY_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../fw/components/telemetry")

set(RENDER_ENGINE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../fw/components/render_engine")

add_library(skin_engine_core STATIC
    "${SKIN_ENGINE_DIR}/src/skin_parser.c"
    "${SKIN_ENGINE_DIR}/src/skin_color.c"
    "${SKIN_ENGINE_DIR}/src/skin_assets.c"
    "${SKIN_ENGINE_DIR}/src/skin_catalog.c"
    "${RENDER_ENGINE_DIR}/render_formatters.c"
)

target_include_directories(skin_engine_core
    PUBLIC
        "${SKIN_ENGINE_DIR}/include"
        "${RENDER_ENGINE_INCLUDE}"
        "${RENDER_ENGINE_DIR}"
        "${TELEMETRY_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/stubs"
)

# Ensure cJSON header is visible to skin_parser.c
get_target_property(CJSON_SOURCE_DIR cjson SOURCE_DIR)
if(CJSON_SOURCE_DIR)
    target_include_directories(skin_engine_core PUBLIC "${CJSON_SOURCE_DIR}")
endif()

target_link_libraries(skin_engine_core PUBLIC cjson)
set_target_properties(skin_engine_core PROPERTIES C_STANDARD 99)

# ==============================================================================
# render_engine — built twice, once per debug configuration
# ==============================================================================
# CONFIG_RENDER_ENGINE_DEBUG is not a logging switch: it changes the layout of
# render_engine_t and render_binding_t (see render_engine.h). Building only one
# configuration would leave the other's #if branches — including the no-op
# shims the firmware relies on in release — uncompiled and free to rot. So both
# get built, and tests/render_engine/test_render_bindings.c runs against each.
#
# The define is PUBLIC on purpose: the library and every consumer of the header
# must agree on the struct layout, or they silently disagree about field offsets.
#
# render_debug.c is in the library because render_engine_reset_bindings() calls
# into it (the overlay's per-binding-index state has to be dropped along with
# the bindings it describes), and because it is the other half of the debug
# configuration — building it here is what keeps its #if branch compiling.
function(add_render_engine_lib name)
    add_library(${name} STATIC
        "${RENDER_ENGINE_DIR}/render_engine.c"
        "${RENDER_ENGINE_DIR}/render_debug.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/stubs/lvgl_stub.c"
    )
    target_include_directories(${name}
        PUBLIC
            "${RENDER_ENGINE_INCLUDE}"
            "${RENDER_ENGINE_DIR}"
            "${TELEMETRY_DIR}"
            "${CMAKE_CURRENT_SOURCE_DIR}/stubs"
    )
    set_target_properties(${name} PROPERTIES C_STANDARD 99)
endfunction()

add_render_engine_lib(render_engine_release)

add_render_engine_lib(render_engine_debug)
target_compile_definitions(render_engine_debug PUBLIC CONFIG_RENDER_ENGINE_DEBUG=1)

# ==============================================================================
# Helper macro: add a single test executable
# ==============================================================================
macro(add_skin_test name src)
    add_executable(${name} "${CMAKE_CURRENT_SOURCE_DIR}/skin_engine/${src}")
    target_link_libraries(${name} PRIVATE skin_engine_core unity)
    set_target_properties(${name} PROPERTIES C_STANDARD 99)
    add_test(NAME ${name} COMMAND ${name})
endmacro()

# ==============================================================================
# Telemetry library (for telemetry_consumer tests)
# ==============================================================================
add_library(telemetry_core STATIC
    "${TELEMETRY_DIR}/telemetry_consumer.c"
)
target_include_directories(telemetry_core
    PUBLIC
        "${TELEMETRY_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/stubs"
)
target_link_libraries(telemetry_core PUBLIC pthread)
set_target_properties(telemetry_core PROPERTIES C_STANDARD 99)

# ==============================================================================
# Test executables
# ==============================================================================
add_skin_test(test_skin_parser  test_skin_parser.c)
add_skin_test(test_skin_assets  test_skin_assets.c)
add_skin_test(test_skin_catalog test_skin_catalog.c)

# Render engine tests
add_executable(test_render_formatters
    "${CMAKE_CURRENT_SOURCE_DIR}/render_engine/test_render_formatters.c"
)
target_link_libraries(test_render_formatters PRIVATE skin_engine_core unity)
set_target_properties(test_render_formatters PROPERTIES C_STANDARD 99)
add_test(NAME test_render_formatters COMMAND test_render_formatters)

# One source, both configurations. render_engine.c pulls in telemetry_consumer
# via render_engine_poll_telemetry(), hence the telemetry_core link.
macro(add_render_bindings_test name engine_lib)
    add_executable(${name}
        "${CMAKE_CURRENT_SOURCE_DIR}/render_engine/test_render_bindings.c"
    )
    target_link_libraries(${name} PRIVATE ${engine_lib} skin_engine_core telemetry_core unity)
    set_target_properties(${name} PROPERTIES C_STANDARD 99)
    add_test(NAME ${name} COMMAND ${name})
endmacro()

add_render_bindings_test(test_render_bindings         render_engine_debug)
add_render_bindings_test(test_render_bindings_release render_engine_release)

# Telemetry consumer tests
add_executable(test_telemetry_consumer
    "${CMAKE_CURRENT_SOURCE_DIR}/telemetry/test_telemetry_consumer.c"
)
target_link_libraries(test_telemetry_consumer PRIVATE telemetry_core unity)
set_target_properties(test_telemetry_consumer PROPERTIES C_STANDARD 99)
add_test(NAME test_telemetry_consumer COMMAND test_telemetry_consumer)

# ==============================================================================
# telemetry_exporter — iRacing provider
# ==============================================================================
# The exporter itself is Windows-only, but decoding iRacing's shared-memory
# region and mapping it onto NormalizedTelemetry is plain arithmetic over a byte
# buffer. stubs/windows.h stands in for the Win32 mapping calls so the provider
# runs here against a synthetic region — no Windows, no iRacing, no hardware.
set(EXPORTER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../telemetry_exporter")
set(IRACING_PROVIDER_DIR "${EXPORTER_DIR}/iracing_provider")

add_library(iracing_provider_core STATIC
    "${IRACING_PROVIDER_DIR}/iracing_yaml.cpp"
    "${IRACING_PROVIDER_DIR}/irsdk_client.cpp"
    "${IRACING_PROVIDER_DIR}/iracing_provider.cpp"
)
target_include_directories(iracing_provider_core
    PUBLIC
        "${IRACING_PROVIDER_DIR}"
        "${EXPORTER_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/stubs"
)
set_target_properties(iracing_provider_core PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

macro(add_exporter_test name src)
    add_executable(${name} "${CMAKE_CURRENT_SOURCE_DIR}/exporter/${src}")
    target_link_libraries(${name} PRIVATE iracing_provider_core unity)
    set_target_properties(${name} PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    add_test(NAME ${name} COMMAND ${name})
endmacro()

add_exporter_test(test_iracing_yaml     test_iracing_yaml.cpp)
add_exporter_test(test_iracing_provider test_iracing_provider.cpp)
# ==============================================================================
# telemetry_exporter — packet packer
# ==============================================================================
# telemetry_packer.cpp is free of <windows.h>: it is arithmetic over a byte
# buffer plus the shared protocol header, so it builds here even though the
# exporter binary is Windows-only. Linking it against telemetry_core lets the
# tests feed a packed frame straight into the firmware's own parser — the only
# place the host and dash halves of the protocol are checked against each other.
set(TELEMETRY_PACKER_DIR "${EXPORTER_DIR}/telemetry_packer")

add_library(telemetry_packer_core STATIC
    "${TELEMETRY_PACKER_DIR}/telemetry_packer.cpp"
)
target_include_directories(telemetry_packer_core
    PUBLIC
        "${EXPORTER_DIR}"
        "${TELEMETRY_DIR}"
)
set_target_properties(telemetry_packer_core PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

add_executable(test_telemetry_packer
    "${CMAKE_CURRENT_SOURCE_DIR}/exporter/test_telemetry_packer.cpp"
)
target_link_libraries(test_telemetry_packer PRIVATE telemetry_packer_core telemetry_core unity)
set_target_properties(test_telemetry_packer PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
add_test(NAME test_telemetry_packer COMMAND test_telemetry_packer)

# ==============================================================================
# telemetry_exporter — stdin console
# ==============================================================================
# The console's parser is pure, and the rest of console_commands.cpp is
# std::thread + iostream, so it builds here. The tests pack what it parses and
# feed that to the firmware's consumer: console line in, dash command out.
add_library(console_core STATIC
    "${EXPORTER_DIR}/console/console_commands.cpp"
)
target_include_directories(console_core
    PUBLIC
        "${EXPORTER_DIR}"
        "${TELEMETRY_DIR}"
)
target_link_libraries(console_core PUBLIC pthread)
set_target_properties(console_core PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

add_executable(test_console_commands
    "${CMAKE_CURRENT_SOURCE_DIR}/exporter/test_console_commands.cpp"
)
target_link_libraries(test_console_commands PRIVATE console_core telemetry_packer_core telemetry_core unity)
set_target_properties(test_console_commands PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
add_test(NAME test_console_commands COMMAND test_console_commands)

# ==============================================================================
# telemetry_exporter — screen bindings (key names, press detection)
# ==============================================================================
# Only the platform-free half: input_bindings.cpp reads GetAsyncKeyState() and
# joyGetPosEx() and stays Windows-only.
add_library(input_names_core STATIC
    "${EXPORTER_DIR}/input/input_names.cpp"
)
target_include_directories(input_names_core PUBLIC "${EXPORTER_DIR}")
set_target_properties(input_names_core PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

add_executable(test_input_names
    "${CMAKE_CURRENT_SOURCE_DIR}/exporter/test_input_names.cpp"
)
target_link_libraries(test_input_names PRIVATE input_names_core unity)
set_target_properties(test_input_names PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
add_test(NAME test_input_names COMMAND test_input_names)

# ==============================================================================
# telemetry_exporter — settings file
# ==============================================================================
# config_file.cpp is cJSON plus std::filesystem; only DefaultConfigPath() looks
# at the platform, so the whole load/save path runs here, real files included.
add_library(config_core STATIC
    "${EXPORTER_DIR}/config/config_file.cpp"
)
target_include_directories(config_core
    PUBLIC
        "${EXPORTER_DIR}"
        "${EXPORTER_DIR}/config"
        "${TELEMETRY_DIR}"
    PRIVATE
        "${CJSON_SOURCE_DIR}"
)
target_link_libraries(config_core PUBLIC input_names_core cjson)
set_target_properties(config_core PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

add_executable(test_config_file
    "${CMAKE_CURRENT_SOURCE_DIR}/exporter/test_config_file.cpp"
)
target_link_libraries(test_config_file PRIVATE config_core unity)
set_target_properties(test_config_file PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
add_test(NAME test_config_file COMMAND test_config_file)

# ==============================================================================
# telemetry_exporter — binding capture
# ==============================================================================
# capture_detector.h is header-only and platform-free; the GetAsyncKeyState /
# joyGetPosEx sampling that feeds it lives in platform/devices.cpp.
add_executable(test_capture_detector
    "${CMAKE_CURRENT_SOURCE_DIR}/exporter/test_capture_detector.cpp"
)
target_include_directories(test_capture_detector PRIVATE "${EXPORTER_DIR}")
target_link_libraries(test_capture_detector PRIVATE unity)
set_target_properties(test_capture_detector PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
add_test(NAME test_capture_detector COMMAND test_capture_detector)

# ==============================================================================
# telemetry_exporter — GUI helpers
# ==============================================================================
# The GUI itself needs SDL2 and Windows; these two pieces of it are plain C++:
# the log hand-over between the session's thread and the GUI's, and the
# frames-per-second meter.
macro(add_gui_test name src)
    add_executable(${name} "${CMAKE_CURRENT_SOURCE_DIR}/exporter/${src}" ${ARGN})
    target_include_directories(${name} PRIVATE "${EXPORTER_DIR}")
    target_link_libraries(${name} PRIVATE unity pthread)
    set_target_properties(${name} PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    add_test(NAME ${name} COMMAND ${name})
endmacro()

add_gui_test(test_log_buffer test_log_buffer.cpp "${EXPORTER_DIR}/gui/log_buffer.cpp")
add_gui_test(test_rate_meter test_rate_meter.cpp)
