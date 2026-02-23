SET(SOURCES screens/ui_Screen1.c
    ui.c
    components/ui_comp_hook.c
    ui_helpers.c)

# Add custom font files if they exist
file(GLOB FONT_SOURCES "fonts/*.c")
if(FONT_SOURCES)
    list(APPEND SOURCES ${FONT_SOURCES})
    message(STATUS "Added font sources: ${FONT_SOURCES}")
endif()

add_library(ui ${SOURCES})
