if(DEFINED IDF_PATH)
    idf_component_register(SRCS "render_engine.c" "render_formatters.c" "render_debug.c"
        INCLUDE_DIRS "include"
        REQUIRES telemetry lvgl
        PRIV_REQUIRES esp_timer
    )
else()
    add_library(render_engine render_engine.c render_formatters.c render_debug.c)
    add_library(SimRacing::RenderEngine ALIAS render_engine)
    target_include_directories(render_engine PUBLIC include)
    target_link_libraries(render_engine PUBLIC SimRacing::Telemetry lvgl)
endif()
