# ==============================================================================
# tests/CMakeLists.txt
# ==============================================================================
# Host-side unit tests for the skin_engine pure-C sub-modules:
#   - skin_color   (color string parsing)
#   - skin_assets  (binary asset magic validation)
#   - skin_binding (binding key → render_engine parameter resolution)
#   - skin_parser  (skin.json → skin_desc_t)
#
# Run with:
#   cmake -B build -DENABLE_TESTING=ON
#   cmake --build build
#   ctest --test-dir build --output-on-failure
# ==============================================================================

cmake_minimum_required(VERSION 3.23)
project(SkinEngineTests C)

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
FetchContent_MakeAvailable(cjson)

# ==============================================================================
# skin_engine_core — the pure-C modules under test
# ==============================================================================
set(SKIN_ENGINE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../fw/components/skin_engine")
set(RENDER_ENGINE_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/../fw/components/render_engine/include")
set(TELEMETRY_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../fw/components/telemetry")

add_library(skin_engine_core STATIC
    "${SKIN_ENGINE_DIR}/src/skin_color.c"
    "${SKIN_ENGINE_DIR}/src/skin_assets.c"
    "${SKIN_ENGINE_DIR}/src/skin_binding.c"
    "${SKIN_ENGINE_DIR}/src/skin_parser.c"
    # render_formatters.c is needed by skin_binding.c (function-pointer table)
    "${CMAKE_CURRENT_SOURCE_DIR}/../fw/components/render_engine/render_formatters.c"
)

target_include_directories(skin_engine_core
    PUBLIC
        "${SKIN_ENGINE_DIR}/include"
        "${RENDER_ENGINE_INCLUDE}"
        "${TELEMETRY_DIR}"
)

# Ensure cJSON header is visible to skin_parser.c
get_target_property(CJSON_SOURCE_DIR cjson SOURCE_DIR)
if(CJSON_SOURCE_DIR)
    target_include_directories(skin_engine_core PUBLIC "${CJSON_SOURCE_DIR}")
endif()

target_link_libraries(skin_engine_core PUBLIC cjson)
set_target_properties(skin_engine_core PROPERTIES C_STANDARD 99)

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
# Test executables
# ==============================================================================
add_skin_test(test_skin_color   test_skin_color.c)
add_skin_test(test_skin_assets  test_skin_assets.c)
add_skin_test(test_skin_binding test_skin_binding.c)
add_skin_test(test_skin_parser  test_skin_parser.c)
