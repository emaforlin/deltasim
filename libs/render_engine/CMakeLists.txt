if(DEFINED IDF_PATH)
    idf_component_register(SRCS "render_engine.c" "render_formatters.c" "render_debug.c" "render_led_strip.c"
        INCLUDE_DIRS "include"
        REQUIRES telemetry lvgl
        PRIV_REQUIRES esp_timer
    )
else()
    # The formatters (telemetry structs in, text out) and the led_strip fill,
    # colour and blink helpers. No LVGL, and nothing that depends on
    # CONFIG_RENDER_ENGINE_DEBUG's struct layout, so one build serves both
    # debug configurations.
    add_library(render_engine_core render_formatters.c render_led_strip.c)
    add_library(SimRacing::RenderEngineCore ALIAS render_engine_core)
    target_include_directories(render_engine_core PUBLIC include)
    target_link_libraries(render_engine_core PUBLIC SimRacing::Telemetry)

    # render_engine_add_library(<name>): the engine itself as a library called
    # <name>, linked to the core and to esp_compat but to no LVGL — the includer
    # supplies lvgl.h. The simulation links the real LVGL below;
    # tests/ builds one copy per debug configuration against its stubs.
    #
    # render_debug.c is part of it because render_engine_reset_bindings() calls
    # into it, and because it is the other half of the debug configuration.
    function(render_engine_add_library name)
        add_library(${name}
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/render_engine.c"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/render_debug.c"
        )
        # PRIVATE: only the .c files include esp_compat.h, not the headers.
        target_link_libraries(${name} PUBLIC render_engine_core PRIVATE SimRacing::EspCompat)
        set_target_properties(${name} PROPERTIES C_STANDARD 99)
    endfunction()

    if(TARGET lvgl)
        render_engine_add_library(render_engine)
        add_library(SimRacing::RenderEngine ALIAS render_engine)
        target_link_libraries(render_engine PUBLIC lvgl)
    endif()
endif()
