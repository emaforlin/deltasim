# ==============================================================================
# External Dependencies Management
# ==============================================================================
# This file manages external dependencies using CMake FetchContent.
# Dependencies are downloaded and built automatically during configuration.
# ==============================================================================

include(FetchContent)

# Configuración global de FetchContent
set(FETCHCONTENT_QUIET OFF)
set(FETCHCONTENT_UPDATES_DISCONNECTED ON)

# ==============================================================================
# LVGL - Light and Versatile Graphics Library
# ==============================================================================
message(STATUS "Configuring LVGL...")

FetchContent_Declare(
    lvgl
    GIT_REPOSITORY https://github.com/lvgl/lvgl.git
    GIT_TAG        v9.5.0        # Same version fw/dependencies.lock pins for the firmware
    GIT_SHALLOW    TRUE            # Solo descargar el commit específico
    GIT_PROGRESS   TRUE
)

FetchContent_MakeAvailable(lvgl)

# Configurar LVGL para que use lv_conf.h desde la raíz del proyecto
target_compile_definitions(lvgl PUBLIC LV_CONF_INCLUDE_SIMPLE)

# ==============================================================================
# cJSON - Lightweight JSON parser (used by skin_engine)
# ==============================================================================
message(STATUS "Configuring cJSON...")

FetchContent_Declare(
    cjson
    GIT_REPOSITORY https://github.com/DaveGamble/cJSON.git
    GIT_TAG        v1.7.18
    GIT_SHALLOW    TRUE
    GIT_PROGRESS   TRUE
)

set(ENABLE_CJSON_TEST OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_AND_STATIC_LIBS OFF CACHE BOOL "" FORCE)
# cJSON's own flags include -Werror; newer toolchains (e.g. MinGW GCC 15) warn
# inside its isnan/isinf calls and break the build. Third-party code, so skip them.
set(ENABLE_CUSTOM_COMPILER_FLAGS OFF CACHE BOOL "" FORCE)

set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
FetchContent_MakeAvailable(cjson)
unset(CMAKE_POLICY_VERSION_MINIMUM)

message(STATUS "External dependencies configured successfully")
