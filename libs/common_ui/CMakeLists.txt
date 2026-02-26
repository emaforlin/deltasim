SET(SOURCES components/ui_comp_engagedgear.c
    components/ui_comp_laptimes.c
    components/ui_comp_speedometer.c
    components/ui_comp.c
    screens/ui_Screen1.c
    ui.c
    components/ui_comp_hook.c
    ui_helpers.c
    fonts/ui_font_Roboto100.c
    fonts/ui_font_Roboto150.c
    fonts/ui_font_Roboto220.c
    fonts/ui_font_Roboto24.c)

add_library(ui ${SOURCES})

