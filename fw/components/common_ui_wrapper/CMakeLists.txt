# Dual-mode CMakeLists.txt for the common_ui wrapper component.
#
# common_ui/ is the raw output directory from SquareLine Studio — it is
# fully overwritten on every export and contains no build logic.
# This wrapper is the stable build config that consumes those sources.
#
# Modes:
#   - ESP-IDF  (IDF_PATH defined): registers as an IDF component.
#   - Desktop CMake (simulation): creates a standard CMake library target.
#
# Sources are collected with GLOB so that SquareLine Studio can freely
# add or remove files without requiring manual updates here.

set(COMMON_UI_DIR "${CMAKE_CURRENT_LIST_DIR}/../../common_ui")

file(GLOB_RECURSE COMMON_UI_SOURCES "${COMMON_UI_DIR}/*.c")

if(DEFINED IDF_PATH)
    # ── ESP-IDF component mode ─────────────────────────────────────────────────
    idf_component_register(
        SRCS ${COMMON_UI_SOURCES}
        INCLUDE_DIRS "${COMMON_UI_DIR}"
        REQUIRES lvgl
    )

    # SquareLine Studio generates #include "lvgl/lvgl.h", but the ESP-IDF
    # component is named "lvgl__lvgl". Create a shim header to bridge the gap.
    idf_component_get_property(lvgl_dir lvgl__lvgl COMPONENT_DIR)

    set(LVGL_WRAPPER_DIR "${CMAKE_CURRENT_BINARY_DIR}/lvgl_wrapper")
    file(MAKE_DIRECTORY "${LVGL_WRAPPER_DIR}/lvgl")
    file(WRITE "${LVGL_WRAPPER_DIR}/lvgl/lvgl.h"
        "/* Auto-generated shim for SquareLine Studio compatibility. Do not edit. */\n"
        "#include \"${lvgl_dir}/lvgl.h\"\n"
    )

    target_include_directories(${COMPONENT_LIB} PUBLIC "${LVGL_WRAPPER_DIR}")

    # Expose the root lv_conf.h to LVGL (required by LV_CONF_INCLUDE_SIMPLE).
    idf_component_get_property(lvgl_lib lvgl__lvgl COMPONENT_LIB)
    target_include_directories(${lvgl_lib} PUBLIC
        "${CMAKE_CURRENT_LIST_DIR}/../../.."
    )

else()
    # ── Desktop CMake mode (simulation) ────────────────────────────────────────
    add_library(ui ${COMMON_UI_SOURCES})
    add_library(SimRacing::CommonUI ALIAS ui)

    target_include_directories(ui PUBLIC "${COMMON_UI_DIR}")

    # Link against LVGL (already configured by ExternalDependencies.cmake).
    target_link_libraries(ui PUBLIC lvgl)

    # SquareLine generates #include "lvgl/lvgl.h". LVGL is fetched under a
    # different path, so we create a symlink-compatible include dir.
    get_target_property(LVGL_SOURCE_DIR lvgl SOURCE_DIR)
    if(LVGL_SOURCE_DIR)
        get_filename_component(LVGL_PARENT_DIR "${LVGL_SOURCE_DIR}" DIRECTORY)

        # Create a symlink so that "lvgl/lvgl.h" resolves correctly.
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

        target_include_directories(ui PUBLIC "${LVGL_PARENT_DIR}")
    else()
        message(WARNING "Could not find LVGL SOURCE_DIR")
    endif()

    set_target_properties(ui PROPERTIES C_STANDARD 99)
endif()
