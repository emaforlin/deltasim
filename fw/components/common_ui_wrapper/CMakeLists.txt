# Wrapper component for common_ui library
# This allows SquareLine Studio generated code to work with ESP-IDF
# without modifying the generated files

set(COMMON_UI_DIR "${CMAKE_CURRENT_LIST_DIR}/../../../libs/common_ui")

# Source files from common_ui
set(SOURCES 
    "${COMMON_UI_DIR}/components/ui_comp_engagedgear.c"
    "${COMMON_UI_DIR}/components/ui_comp_laptimes.c"
    "${COMMON_UI_DIR}/components/ui_comp_speedometer.c"
    "${COMMON_UI_DIR}/components/ui_comp.c"
    "${COMMON_UI_DIR}/screens/ui_Screen1.c"
    "${COMMON_UI_DIR}/ui.c"
    "${COMMON_UI_DIR}/components/ui_comp_hook.c"
    "${COMMON_UI_DIR}/ui_helpers.c"
    "${COMMON_UI_DIR}/fonts/ui_font_Roboto100.c"
    "${COMMON_UI_DIR}/fonts/ui_font_Roboto150.c"
    "${COMMON_UI_DIR}/fonts/ui_font_Roboto220.c"
    "${COMMON_UI_DIR}/fonts/ui_font_Roboto24.c"
)

idf_component_register(
    SRCS ${SOURCES}
    INCLUDE_DIRS "${COMMON_UI_DIR}"
    REQUIRES lvgl
)

# SquareLine Studio compatibility: Create wrapper for "lvgl/lvgl.h"
# SquareLine generates #include "lvgl/lvgl.h" but ESP-IDF installs as "lvgl__lvgl"
set(LVGL_WRAPPER_DIR "${CMAKE_CURRENT_BINARY_DIR}/lvgl_wrapper")
set(LVGL_WRAPPER_HEADER "${LVGL_WRAPPER_DIR}/lvgl/lvgl.h")

file(MAKE_DIRECTORY "${LVGL_WRAPPER_DIR}/lvgl")
file(WRITE "${LVGL_WRAPPER_HEADER}" 
    "/* Auto-generated wrapper for SquareLine Studio compatibility */\n"
    "#include \"lvgl.h\"\n"
)

target_include_directories(${COMPONENT_LIB} PRIVATE 
    "${LVGL_WRAPPER_DIR}"
)
