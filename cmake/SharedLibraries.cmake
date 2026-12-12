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
simracing_add_lib(esp_compat    SimRacing::EspCompat)
simracing_add_lib(telemetry     SimRacing::Telemetry)
simracing_add_lib(render_engine SimRacing::RenderEngineCore)
simracing_add_lib(skin_engine   SimRacing::SkinEngineCore)
simracing_add_lib(fw_update     SimRacing::FwUpdateCore)
simracing_add_lib(cert_store    SimRacing::CertStoreCore)
simracing_add_lib(license       SimRacing::LicenseCore)
# Without LVGL this only defines dash_app_add_library(), so there is no target
# to test for; the include_guard above already keeps it to one add.
add_subdirectory("${SIMRACING_LIBS_DIR}/dash_app" "${CMAKE_BINARY_DIR}/libs/dash_app")

# Binding/screen debug instrumentation. Mirrors CONFIG_RENDER_ENGINE_DEBUG from
# the firmware Kconfig; PUBLIC so the engine and its callers agree on the
# render_engine_t layout. render_engine_core does not depend on that layout.
# Only the simulation's render_engine has it; tests/ builds its own copies.
option(RENDER_ENGINE_DEBUG "Enable render engine binding debug instrumentation" OFF)
if(RENDER_ENGINE_DEBUG AND TARGET render_engine)
    target_compile_definitions(render_engine PUBLIC CONFIG_RENDER_ENGINE_DEBUG=1)
    message(STATUS "  ✓ Render engine debug instrumentation ENABLED")
endif()

message(STATUS "  ✓ protocol, esp_compat, telemetry, render_engine, skin_engine, fw_update, cert_store, license, dash_app configured")
