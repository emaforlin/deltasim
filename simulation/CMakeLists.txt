# ==============================================================================
# SimRacing Dashboard - Simulation Project
# ==============================================================================
# Desktop simulation using SDL2 for development and testing
# ==============================================================================

cmake_minimum_required(VERSION 3.23)

project(SimulationDashboard
    VERSION 1.0.0
    DESCRIPTION "SimRacing Dashboard Simulation Application"
    LANGUAGES C CXX
)

# ==============================================================================
# Project Options
# ==============================================================================
option(USE_FREERTOS "Enable FreeRTOS for simulation" OFF)
option(LV_USE_DRAW_SDL "Use SDL draw unit" OFF)
option(LV_USE_LIBPNG "Use libpng to decode PNG" OFF)
option(LV_USE_LIBJPEG_TURBO "Use libjpeg turbo to decode JPEG" OFF)
option(LV_USE_FFMPEG "Use ffmpeg for video" OFF)
option(LV_USE_FREETYPE "Use freetype library" OFF)
option(ASAN "Enable AddressSanitizer" OFF)

# ==============================================================================
# Configuration
# ==============================================================================
set(EXECUTABLE_OUTPUT_PATH ${CMAKE_BINARY_DIR}/bin)
set(WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})

# FreeRTOS configuration
if(USE_FREERTOS)
    set(FREERTOS_PORT "GCC_POSIX" CACHE STRING "FreeRTOS port for POSIX")
    message(STATUS "FreeRTOS enabled with port: ${FREERTOS_PORT}")
endif()

# ==============================================================================
# External Dependencies
# ==============================================================================

# SDL2 (required for simulation)
find_package(SDL2 REQUIRED)
message(STATUS "SDL2 found: ${SDL2_INCLUDE_DIRS}")

# Configure LVGL with project-specific lv_conf.h
target_include_directories(lvgl PUBLIC 
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${SDL2_INCLUDE_DIRS}
)

# Conditional dependencies based on options
if(LV_USE_DRAW_SDL)
    set(CMAKE_MODULE_PATH ${CMAKE_MODULE_PATH} "${CMAKE_SOURCE_DIR}/cmake")
    find_package(SDL2_image REQUIRED)
    target_include_directories(lvgl PUBLIC ${SDL2_IMAGE_INCLUDE_DIRS})
    add_compile_definitions(LV_USE_DRAW_SDL=1)
endif()

if(LV_USE_LIBPNG)
    find_package(PNG REQUIRED)
    target_include_directories(lvgl PUBLIC ${PNG_INCLUDE_DIRS})
    add_compile_definitions(LV_USE_LIBPNG=1)
endif()

if(LV_USE_LIBJPEG_TURBO)
    find_package(JPEG REQUIRED)
    target_include_directories(lvgl PUBLIC ${JPEG_INCLUDE_DIRS})
    add_compile_definitions(LV_USE_LIBJPEG_TURBO=1)
endif()

if(LV_USE_FREETYPE)
    find_package(Freetype REQUIRED)
    target_include_directories(lvgl PUBLIC ${FREETYPE_INCLUDE_DIRS})
endif()

# ==============================================================================
# LVGL Pro Project (optional)
# ==============================================================================
set(LVGL_PRO_PROJECT_DIR "" CACHE PATH "Path to LVGL Pro Project folder")

if(LVGL_PRO_PROJECT_DIR)
    if(EXISTS "${LVGL_PRO_PROJECT_DIR}/CMakeLists.txt")
        add_subdirectory(${LVGL_PRO_PROJECT_DIR} ui)
        message(STATUS "LVGL Pro Project enabled from: ${LVGL_PRO_PROJECT_DIR}")
        set(HAS_LVGL_PRO TRUE)
    else()
        message(WARNING "LVGL_PRO_PROJECT_DIR specified but no CMakeLists.txt found")
        set(HAS_LVGL_PRO FALSE)
    endif()
else()
    set(HAS_LVGL_PRO FALSE)
endif()

# ==============================================================================
# Source Files
# ==============================================================================

# HAL (Hardware Abstraction Layer) specific to simulation
file(GLOB_RECURSE HAL_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/hal/*.c")

# Main application sources
set(MAIN_SOURCES
    src/mouse_cursor_icon.c
    src/hal/hal.c
    ${HAL_SOURCES}
)

# Add FreeRTOS sources if enabled
if(USE_FREERTOS)
    list(APPEND MAIN_SOURCES
        src/freertos_main.c
        src/freertos/freertos_posix_port.c
    )
    
    # FreeRTOS-specific include directories
    target_include_directories(freertos_kernel PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/config
    )
    
    # FreeRTOS configuration
    add_library(freertos_config INTERFACE)
    target_include_directories(freertos_config SYSTEM INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/config)
    target_compile_definitions(freertos_config INTERFACE projCOVERAGE_TEST=0)
else()
    list(APPEND MAIN_SOURCES
        src/main.c
        src/telemetry_injector.c
    )
endif()

# ==============================================================================
# Executable Target
# ==============================================================================
add_executable(simulation_main ${MAIN_SOURCES})

# Compile definitions
target_compile_definitions(simulation_main PRIVATE
    LV_CONF_INCLUDE_SIMPLE
    $<$<BOOL:${LV_USE_DRAW_SDL}>:LV_USE_DRAW_SDL=1>
    $<$<BOOL:${LV_USE_LIBPNG}>:LV_USE_LIBPNG=1>
    $<$<BOOL:${LV_USE_LIBJPEG_TURBO}>:LV_USE_LIBJPEG_TURBO=1>
    $<$<BOOL:${LV_USE_FFMPEG}>:LV_USE_FFMPEG=1>
)

# Include directories
target_include_directories(simulation_main PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/hal
    ${CMAKE_CURRENT_SOURCE_DIR}/config
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${SDL2_INCLUDE_DIRS}
)

# ==============================================================================
# Link Libraries
# ==============================================================================
set(MAIN_LIBS
    # Shared libraries from monorepo
    # SimRacing::CommonUI
    SimRacing::Telemetry
    SimRacing::RenderEngine
    SimRacing::SkinEngine
    
    # External dependencies
    lvgl
    # lvgl::examples
    # lvgl::demos
    # lvgl::thorvg
    
    # System libraries
    ${SDL2_LIBRARIES}
)

# Add conditional libraries
if(LV_USE_DRAW_SDL)
    list(APPEND MAIN_LIBS ${SDL2_IMAGE_LIBRARIES})
endif()

if(LV_USE_LIBPNG)
    list(APPEND MAIN_LIBS ${PNG_LIBRARIES})
endif()

if(LV_USE_LIBJPEG_TURBO)
    list(APPEND MAIN_LIBS ${JPEG_LIBRARIES})
endif()

if(LV_USE_FFMPEG)
    list(APPEND MAIN_LIBS avformat avcodec avutil swscale z)
endif()

if(LV_USE_FREETYPE)
    list(APPEND MAIN_LIBS ${FREETYPE_LIBRARIES})
endif()

if(USE_FREERTOS)
    list(APPEND MAIN_LIBS freertos_kernel freertos_config)
endif()

if(HAS_LVGL_PRO)
    list(APPEND MAIN_LIBS lib-ui)
    target_compile_definitions(lib-ui PUBLIC LV_LVGL_H_INCLUDE_SIMPLE)
    target_include_directories(lib-ui PUBLIC
        ${LVGL_PRO_PROJECT_DIR}
        ${CMAKE_SOURCE_DIR}
    )
endif()

# Platform-specific libraries
if(NOT MSVC)
    list(APPEND MAIN_LIBS m pthread)
endif()

target_link_libraries(simulation_main PRIVATE ${MAIN_LIBS})

# ==============================================================================
# Windows Console Setup
# ==============================================================================
# Ensure console is available for logging on Windows
if(WIN32)
    if(MSVC)
        target_link_options(simulation_main PRIVATE "/SUBSYSTEM:CONSOLE")
    else()
        target_link_options(simulation_main PRIVATE "-mconsole")
    endif()
endif()

# ==============================================================================
# Compiler Options (Debug Build)
# ==============================================================================
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    message(STATUS "Debug mode enabled for simulation")
    
    target_compile_options(simulation_main PRIVATE
        $<$<C_COMPILER_ID:GNU,Clang>:
            -Wall
            -Wextra
            -Wshadow
            -Wdouble-promotion
            -Wformat-security
            -Wpointer-arith
            -Wundef
            -Wuninitialized
            -Wunreachable-code
        >
    )
    
    # AddressSanitizer
    if(ASAN)
        message(STATUS "AddressSanitizer enabled")
        target_compile_options(simulation_main PRIVATE
            -fsanitize=address
            -fno-omit-frame-pointer
        )
        target_link_options(simulation_main PRIVATE
            -fsanitize=address
        )
    endif()
endif()

# ==============================================================================
# Custom Targets
# ==============================================================================

# Target to run the simulation
add_custom_target(run_simulation
    COMMAND ${CMAKE_BINARY_DIR}/bin/simulation_main
    DEPENDS simulation_main
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    COMMENT "Running simulation..."
)

# ==============================================================================
# Installation (Optional)
# ==============================================================================
install(TARGETS simulation_main
    RUNTIME DESTINATION bin
    COMPONENT simulation
)

message(STATUS "Simulation project configured successfully")
