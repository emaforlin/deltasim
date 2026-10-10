# ==============================================================================
# SharedLibraries.cmake
# ==============================================================================
# The portable libraries in libs/, in dependency order: the same source files
# the firmware builds, no copies. Each library's CMakeLists has a desktop
# branch next to its ESP-IDF one; with an lvgl target present (the simulation)
# it defines the full targets as well as the LVGL-free cores.
#
# Included by the root project (simulation) and by tests/. A library some
# earlier project already added is skipped — the exporter adds protocol on its
# own — and the whole file runs once per build.
#
# libs/ has no CMakeLists.txt of its own on purpose: ESP-IDF would take a
# directory in EXTRA_COMPONENT_DIRS that has one for a single component and
# stop looking for the libraries inside it.
# ==============================================================================

include_guard(GLOBAL)

message(STATUS "Configuring shared libraries from libs/...")

set(SIMRACING_LIBS_DIR "${CMAKE_CURRENT_LIST_DIR}/../libs")

# simracing_add_lib(<dir> <target>): add libs/<dir> unless <target> exists.
function(simracing_add_lib dir target)
    if(NOT TARGET ${target})
        add_subdirectory("${SIMRACING_LIBS_DIR}/${dir}" "${CMAKE_BINARY_DIR}/libs/${dir}")
    endif()
endfunction()

simracing_add_lib(protocol      SimRacing::Protocol)
simracing_add_lib(telemetry     SimRacing::Telemetry)
simracing_add_lib(render_engine SimRacing::RenderEngineCore)
simracing_add_lib(skin_engine   SimRacing::SkinEngineCore)

# Binding/screen debug instrumentation. Mirrors CONFIG_RENDER_ENGINE_DEBUG from
# the firmware Kconfig; PUBLIC so the engine and its callers agree on the
# render_engine_t layout. render_engine_core does not depend on that layout.
# Only the simulation's render_engine has it; tests/ builds its own copies.
option(RENDER_ENGINE_DEBUG "Enable render engine binding debug instrumentation" OFF)
if(RENDER_ENGINE_DEBUG AND TARGET render_engine)
    target_compile_definitions(render_engine PUBLIC CONFIG_RENDER_ENGINE_DEBUG=1)
    message(STATUS "  ✓ Render engine debug instrumentation ENABLED")
endif()

# simulation/include provides esp_compat.h, the ESP-IDF error, heap and timer
# shims the libraries use off-target.
if(TARGET render_engine)
    target_include_directories(render_engine PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../simulation/include")
endif()
# PUBLIC: the skin_engine headers include esp_compat.h, and skin_engine gets it
# through the core.
if(TARGET skin_engine)
    target_include_directories(skin_engine_core PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../simulation/include")
endif()

message(STATUS "  ✓ protocol, telemetry, render_engine, skin_engine configured")
