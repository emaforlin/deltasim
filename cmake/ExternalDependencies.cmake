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
    GIT_TAG        release/v9.5  # Usar release branch para versión estable
    GIT_SHALLOW    TRUE            # Solo descargar el commit específico
    GIT_PROGRESS   TRUE
)

FetchContent_MakeAvailable(lvgl)

# Configurar LVGL para que use lv_conf.h desde la raíz del proyecto
target_compile_definitions(lvgl PUBLIC LV_CONF_INCLUDE_SIMPLE)

# ==============================================================================
# FreeRTOS Kernel (Optional - only if USE_FREERTOS is enabled)
# ==============================================================================
if(USE_FREERTOS)
    message(STATUS "Configuring FreeRTOS Kernel...")
    
    FetchContent_Declare(
        freertos_kernel
        GIT_REPOSITORY https://github.com/FreeRTOS/FreeRTOS-Kernel.git
        GIT_TAG        V11.1.0        # Versión estable específica
        GIT_SHALLOW    TRUE
        GIT_PROGRESS   TRUE
    )
    
    # Opciones de FreeRTOS antes de hacer available
    set(FREERTOS_PORT "GCC_POSIX" CACHE STRING "FreeRTOS port")
    
    FetchContent_MakeAvailable(freertos_kernel)
    
    # Crear alias para mantener compatibilidad
    if(TARGET freertos_kernel)
        add_library(SimRacing::FreeRTOS ALIAS freertos_kernel)
    endif()
else()
    message(STATUS "FreeRTOS disabled - skipping")
endif()

message(STATUS "External dependencies configured successfully")
