# ==============================================================================
# SharedLibraries.cmake
# ==============================================================================
# The firmware components the simulation shares, built from fw/components/ —
# the exact same source files, no copies. Each component's CMakeLists has a
# desktop branch next to its ESP-IDF one; with LVGL present (it is, here) it
# defines the full targets as well as the LVGL-free cores.
#
# simulation/include provides esp_compat.h, the ESP-IDF error, heap and timer
# shims the components use off-target.
# ==============================================================================

message(STATUS "Configuring shared libraries from fw/components/...")

add_subdirectory(
    "${CMAKE_SOURCE_DIR}/fw/components/telemetry"
    "${CMAKE_BINARY_DIR}/telemetry"
)

add_subdirectory(
    "${CMAKE_SOURCE_DIR}/fw/components/render_engine"
    "${CMAKE_BINARY_DIR}/render_engine"
)
target_include_directories(render_engine PRIVATE "${CMAKE_SOURCE_DIR}/simulation/include")

# Binding/screen debug instrumentation. Mirrors CONFIG_RENDER_ENGINE_DEBUG from
# the firmware Kconfig; PUBLIC so the engine and its callers agree on the
# render_engine_t layout. render_engine_core does not depend on that layout.
option(RENDER_ENGINE_DEBUG "Enable render engine binding debug instrumentation" OFF)
if(RENDER_ENGINE_DEBUG)
    target_compile_definitions(render_engine PUBLIC CONFIG_RENDER_ENGINE_DEBUG=1)
    message(STATUS "  ✓ Render engine debug instrumentation ENABLED")
endif()

add_subdirectory(
    "${CMAKE_SOURCE_DIR}/fw/components/skin_engine"
    "${CMAKE_BINARY_DIR}/skin_engine"
)
# PUBLIC: the skin_engine headers include esp_compat.h, and skin_engine gets it
# through the core.
target_include_directories(skin_engine_core PUBLIC "${CMAKE_SOURCE_DIR}/simulation/include")

message(STATUS "  ✓ telemetry, render_engine, skin_engine configured")
