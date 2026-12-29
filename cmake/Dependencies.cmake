# ==============================================================================
# Dependencies.cmake — every FetchContent dependency, declared once
# ==============================================================================
# Included by the root project, tests/ and telemetry_exporter/ (the latter two
# also configure on their own). Each one declares everything here and then
# fetches only what it needs:
#
#   include(${CMAKE_CURRENT_LIST_DIR}/../cmake/Dependencies.cmake)
#   simracing_fetch(cjson unity)
#
# Every GIT_TAG is a release tag, never a branch, so a configure today and one
# next month build the same code.
# ==============================================================================

include_guard(GLOBAL)

include(FetchContent)

set(FETCHCONTENT_QUIET OFF)
set(FETCHCONTENT_UPDATES_DISCONNECTED ON)

# Everything links static. Set before cJSON: its option(BUILD_SHARED_LIBS ... ON)
# would otherwise put ON in the cache, turning every untyped add_library() into
# a DLL the exes need next to them on Windows (they fail with 0xc0000135).
set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build shared libraries")

# LVGL — same version fw/dependencies.lock pins for the firmware (lvgl/lvgl).
# The simulation's lv_conf.h comes from LV_BUILD_CONF_DIR, set by the caller.
FetchContent_Declare(
    lvgl
    GIT_REPOSITORY https://github.com/lvgl/lvgl.git
    GIT_TAG        v9.5.0
    GIT_SHALLOW    TRUE
    GIT_PROGRESS   TRUE
)
# Nothing links lvgl_demos or lvgl_examples; without these they'd still build
# as part of `all`, which is what the workflow presets build.
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)

# cJSON — skin_engine's parser and the exporter's settings file.
FetchContent_Declare(
    cjson
    GIT_REPOSITORY https://github.com/DaveGamble/cJSON.git
    GIT_TAG        v1.7.18
    GIT_SHALLOW    TRUE
)
set(ENABLE_CJSON_TEST OFF CACHE BOOL "" FORCE)
set(ENABLE_CJSON_UNINSTALL OFF CACHE BOOL "" FORCE)
set(ENABLE_TARGET_EXPORT OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_AND_STATIC_LIBS OFF CACHE BOOL "" FORCE)
set(CJSON_OVERRIDE_BUILD_SHARED_LIBS ON CACHE BOOL "" FORCE)
set(CJSON_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
# cJSON's own flags include -Werror; newer toolchains (e.g. MinGW GCC 15) warn
# inside its isnan/isinf calls and break the build. Third-party code, so skip them.
set(ENABLE_CUSTOM_COMPILER_FLAGS OFF CACHE BOOL "" FORCE)

# Unity — host tests and the simulation's LVGL integration test.
FetchContent_Declare(
    unity
    GIT_REPOSITORY https://github.com/ThrowTheSwitch/Unity.git
    GIT_TAG        v2.6.0
    GIT_SHALLOW    TRUE
)

# Dear ImGui — the exporter GUI. No CMakeLists upstream: fetching only downloads,
# and telemetry_exporter/gui builds the library itself.
FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG        v1.92.9b
    GIT_SHALLOW    TRUE
)

# Mbed TLS — the exporter's check of a downloaded firmware's signature. Fetching
# only downloads: SOURCE_SUBDIR names a directory that does not exist, and
# telemetry_exporter/app/update builds the few sources it needs. Its own
# CMakeLists would read our ENABLE_TESTING as "build Mbed TLS's tests", and needs
# its framework submodule.
FetchContent_Declare(
    mbedtls
    GIT_REPOSITORY https://github.com/Mbed-TLS/mbedtls.git
    GIT_TAG        v3.6.8
    GIT_SHALLOW    TRUE
    GIT_SUBMODULES ""
    SOURCE_SUBDIR  download-only
)

# FetchContent_MakeAvailable() plus the fix-ups the dependencies need. Safe to
# call again for something already fetched (tests/ under the root does).
# A macro, not a function: FetchContent_MakeAvailable() sets <dep>_SOURCE_DIR
# in the caller's scope, and gui/ reads imgui_SOURCE_DIR.
macro(simracing_fetch)
    set(_simracing_fetch_deps ${ARGN})

    # cJSON still asks for CMake 3.0, which CMake 4 refuses.
    set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
    FetchContent_MakeAvailable(${_simracing_fetch_deps})
    unset(CMAKE_POLICY_VERSION_MINIMUM)

    # cJSON's CMakeLists does not export include dirs on its target.
    if("cjson" IN_LIST _simracing_fetch_deps)
        target_include_directories(cjson INTERFACE "${cjson_SOURCE_DIR}")
    endif()
    unset(_simracing_fetch_deps)
endmacro()
