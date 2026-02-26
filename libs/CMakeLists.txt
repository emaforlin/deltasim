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
# en cada exportación, creando únicamente el target 'ui'.
# 
# La configuración adicional (includes, linking) se hace aquí como wrapper.

# Incluir el CMakeLists.txt generado (crea el target 'ui')
add_subdirectory(common_ui)

# ============ WRAPPER: Configuración adicional del target 'ui' ============

# Crear alias para otros proyectos del monorepo
add_library(SimRacing::CommonUI ALIAS ui)

# Obtener el directorio fuente de LVGL (descargado via FetchContent)
get_target_property(LVGL_SOURCE_DIR lvgl SOURCE_DIR)
if(LVGL_SOURCE_DIR)
    get_filename_component(LVGL_PARENT_DIR "${LVGL_SOURCE_DIR}" DIRECTORY)
    
    # Crear symlink para que "lvgl/lvgl.h" funcione
    # SquareLine Studio genera #include "lvgl/lvgl.h" 
    # pero LVGL está en lvgl-src/lvgl.h
    set(LVGL_SYMLINK_DIR "${LVGL_PARENT_DIR}/lvgl")
    
    if(NOT EXISTS "${LVGL_SYMLINK_DIR}")
        execute_process(
            COMMAND ${CMAKE_COMMAND} -E create_symlink 
                    "${LVGL_SOURCE_DIR}" 
                    "${LVGL_SYMLINK_DIR}"
            RESULT_VARIABLE SYMLINK_RESULT
        )
        if(SYMLINK_RESULT EQUAL 0)
            message(STATUS "  - Created LVGL symlink for SquareLine Studio compatibility")
        else()
            message(WARNING "Could not create LVGL symlink")
        endif()
    endif()
    
    # Agregar directorio padre de LVGL para que "lvgl/lvgl.h" funcione
    target_include_directories(ui PUBLIC ${LVGL_PARENT_DIR})
    
    message(STATUS "  - LVGL include path: ${LVGL_PARENT_DIR}")
else()
    message(WARNING "Could not find LVGL SOURCE_DIR")
endif()

# Exponer el directorio common_ui para los headers
target_include_directories(ui
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/common_ui>
        $<INSTALL_INTERFACE:include>
)

# Enlazar con LVGL
target_link_libraries(ui PUBLIC lvgl)

# Propiedades del target
set_target_properties(ui PROPERTIES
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
