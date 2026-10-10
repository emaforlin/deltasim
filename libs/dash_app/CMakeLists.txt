# Dual-mode CMakeLists.txt for dash_app: system-command dispatch, shared by the
# firmware and the simulation.

if(DEFINED IDF_PATH)
    idf_component_register(SRCS "dash_app.c"
        INCLUDE_DIRS "include"
        REQUIRES skin_engine render_engine protocol
        PRIV_REQUIRES esp_timer
    )
else()
    # dash_app_add_library(<name>): dispatch as a library called <name>,
    # against the skin and render engines' LVGL-free cores. The LVGL half of
    # those engines (skin_engine_stage/commit/show_screen,
    # render_engine_refresh_all) is left for the consumer to link: the
    # simulation links the real engines below, tests/ links fakes that record
    # each call.
    function(dash_app_add_library name)
        add_library(${name} "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/dash_app.c")
        target_include_directories(${name} PUBLIC "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/include")
        target_link_libraries(${name} PUBLIC SimRacing::SkinEngineCore SimRacing::Protocol)
        set_target_properties(${name} PROPERTIES C_STANDARD 99)
    endfunction()

    if(TARGET lvgl)
        dash_app_add_library(dash_app)
        add_library(SimRacing::DashApp ALIAS dash_app)
        # PUBLIC render_engine: it carries CONFIG_RENDER_ENGINE_DEBUG, which
        # decides whether render_debug.h's overlay calls are real.
        target_link_libraries(dash_app PUBLIC SimRacing::SkinEngine SimRacing::RenderEngine)
    endif()
endif()
