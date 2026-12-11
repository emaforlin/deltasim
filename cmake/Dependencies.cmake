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

# mbedTLS — the signature check of libs/license on the desktop. Same version as
# ESP-IDF v5.5.3's components/mbedtls, so the host tests and the board run the
# same verifier. Only mbedcrypto is built.
FetchContent_Declare(
    mbedtls
    GIT_REPOSITORY https://github.com/Mbed-TLS/mbedtls.git
    GIT_TAG        v3.6.5
    GIT_SHALLOW    TRUE
)

# A function, so these variables stay in it: mbedTLS has its own
# option(ENABLE_TESTING), the same name as the root's, and would build its test
# suites if it saw ours.
function(_simracing_fetch_mbedtls)
    if(TARGET MbedTLS::mbedcrypto)
        return()
    endif()
    set(ENABLE_TESTING OFF)
    set(ENABLE_PROGRAMS OFF)
    set(MBEDTLS_FATAL_WARNINGS OFF)
    set(GEN_FILES OFF)
    set(USE_SHARED_MBEDTLS_LIBRARY OFF)
    set(USE_STATIC_MBEDTLS_LIBRARY ON)
    set(DISABLE_PACKAGE_CONFIG_AND_INSTALL ON)
    set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)  # option() keeps the normal variables above
    FetchContent_MakeAvailable(mbedtls)
    # Only mbedcrypto is linked; the TLS and X.509 libraries stay out of `all`.
    set_target_properties(mbedtls mbedx509 PROPERTIES EXCLUDE_FROM_ALL TRUE)
endfunction()

# FetchContent_MakeAvailable() plus the fix-ups the dependencies need. Safe to
# call again for something already fetched (tests/ under the root does).
# A macro, not a function: FetchContent_MakeAvailable() sets <dep>_SOURCE_DIR
# in the caller's scope, and gui/ reads imgui_SOURCE_DIR.
macro(simracing_fetch)
    set(_simracing_fetch_deps ${ARGN})

    # mbedTLS has its own fetch function (see above), never a bare MakeAvailable.
    if("mbedtls" IN_LIST _simracing_fetch_deps)
        list(REMOVE_ITEM _simracing_fetch_deps mbedtls)
        _simracing_fetch_mbedtls()
    endif()

    # cJSON still asks for CMake 3.0, which CMake 4 refuses.
    set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
    if(_simracing_fetch_deps)
        FetchContent_MakeAvailable(${_simracing_fetch_deps})
    endif()
    unset(CMAKE_POLICY_VERSION_MINIMUM)

    # cJSON's CMakeLists does not export include dirs on its target.
    if("cjson" IN_LIST _simracing_fetch_deps)
        target_include_directories(cjson INTERFACE "${cjson_SOURCE_DIR}")
    endif()
    unset(_simracing_fetch_deps)
endmacro()
