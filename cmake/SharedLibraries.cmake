# ==============================================================================
# SharedLibraries.cmake
# ==============================================================================
# Configures the shared libraries (telemetry, common_ui) for desktop CMake
# builds (i.e. the simulation). These are the exact same source files used
# by the firmware, so there is no duplication.
#
# Both components support dual-mode CMakeLists that detect whether they are
# being built under ESP-IDF or standard CMake and behave accordingly.
# ==============================================================================

message(STATUS "Configuring shared libraries from fw/components/...")

# Telemetry library — no external dependencies
add_subdirectory(
    "${CMAKE_SOURCE_DIR}/fw/components/telemetry"
    "${CMAKE_BINARY_DIR}/telemetry"
)
message(STATUS "  ✓ Telemetry library configured")

# Common UI library — depends on LVGL (must be configured beforehand).
# Sources live in fw/ui/ (SquareLine Studio output — not inside components/ so
# ESP-IDF does not try to scan it as a component).
# Build config lives in fw/components/common_ui_wrapper/ (stable, never overwritten).
# add_subdirectory(
#     "${CMAKE_SOURCE_DIR}/fw/components/common_ui_wrapper"
#     "${CMAKE_BINARY_DIR}/common_ui_wrapper"
# )
# message(STATUS "  ✓ Common UI library configured")

# Render engine — depends on Telemetry only (pure C, no ESP-IDF deps)
add_subdirectory(
    "${CMAKE_SOURCE_DIR}/fw/components/render_engine"
    "${CMAKE_BINARY_DIR}/render_engine"
)

# esp_compat.h — ESP-IDF logging/heap stubs used by the debug instrumentation.
target_include_directories(render_engine PRIVATE
    "${CMAKE_SOURCE_DIR}/simulation/include"
)

# Binding/screen debug instrumentation. Mirrors CONFIG_RENDER_ENGINE_DEBUG from
# the firmware Kconfig; PUBLIC so the engine and its callers agree on the
# render_engine_t layout.
option(RENDER_ENGINE_DEBUG "Enable render engine binding debug instrumentation" OFF)
if(RENDER_ENGINE_DEBUG)
    target_compile_definitions(render_engine PUBLIC CONFIG_RENDER_ENGINE_DEBUG=1)
    message(STATUS "  ✓ Render engine debug instrumentation ENABLED")
endif()

message(STATUS "  ✓ Render engine configured")

# Skin engine — depends on LVGL, Render engine, cJSON
add_subdirectory(
    "${CMAKE_SOURCE_DIR}/fw/components/skin_engine"
    "${CMAKE_BINARY_DIR}/skin_engine"
)
target_include_directories(skin_engine PRIVATE
    "${CMAKE_SOURCE_DIR}/simulation/include"
)
message(STATUS "  ✓ Skin engine configured")

message(STATUS "All shared libraries configured successfully")
