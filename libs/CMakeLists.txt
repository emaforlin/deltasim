# ==============================================================================
# Shared Libraries
# ==============================================================================
# This file orchestrates all shared libraries in the monorepo.
# Libraries are built in dependency order.
# ==============================================================================

message(STATUS "Configuring shared libraries...")

# ==============================================================================
# 1. External Dependencies (LVGL, FreeRTOS)
# ==============================================================================
# These are managed by ExternalDependencies.cmake via FetchContent
# and are already available at this point

# ==============================================================================
# 2. Telemetry Library (no dependencies on other internal libs)
# ==============================================================================
add_subdirectory(telemetry)
message(STATUS "  ✓ Telemetry library configured")

# ==============================================================================
# 3. Common UI Library (depends on LVGL)
# ==============================================================================
# NOTA: La carpeta common_ui contiene archivos generados automáticamente por
# herramienta externa (SquareLine Studio). Su CMakeLists.txt se sobrescribe
# en cada exportación, por lo que definimos la librería aquí.

# Archivos generados (ajustar si cambian en futuras exportaciones)
set(COMMON_UI_SOURCES
    common_ui/components/ui_comp_engagedgear.c
    common_ui/components/ui_comp_laptimes.c
    common_ui/components/ui_comp_speedometer.c
    common_ui/components/ui_comp.c
    common_ui/screens/ui_Screen1.c
    common_ui/ui.c
    common_ui/components/ui_comp_hook.c
    common_ui/ui_helpers.c
    common_ui/fonts/ui_font_Roboto100.c
    common_ui/fonts/ui_font_Roboto150.c
    common_ui/fonts/ui_font_Roboto220.c
    common_ui/fonts/ui_font_Roboto24.c
)

# Crear librería
add_library(common_ui ${COMMON_UI_SOURCES})
add_library(SimRacing::CommonUI ALIAS common_ui)

# Include directories: exponer el directorio common_ui para los headers
target_include_directories(common_ui
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/common_ui>
        $<INSTALL_INTERFACE:include>
)

# Enlazar con LVGL
target_link_libraries(common_ui
    PUBLIC
        lvgl
)

# Propiedades del target
set_target_properties(common_ui PROPERTIES
    C_STANDARD 99
)

message(STATUS "  ✓ Common UI library configured")

# ==============================================================================
# Export Configuration
# ==============================================================================
# Export targets for easy consumption by projects
# Projects can use: target_link_libraries(mytarget SimRacing::CommonUI)

# Note: External dependencies (lvgl, freertos_kernel) are already available
# and don't need to be re-exported

message(STATUS "All shared libraries configured successfully")
