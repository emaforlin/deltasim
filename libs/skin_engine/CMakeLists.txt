if(DEFINED IDF_PATH)
    idf_component_register(SRC_DIRS "src"
        INCLUDE_DIRS "include"
        REQUIRES
            render_engine
            esp_common
            json
            lvgl
            lvgl_port
    )
else()
    # What the host tests reach: skin.json parsing, colours, asset checks and the
    # skin catalog. It builds without an LVGL target, but not without lvgl.h:
    # skin_assets.h pulls it in through skin_engine.h, and skin_assets.c frees
    # fonts with lv_binfont_destroy(). The includer supplies lvgl.h — the real
    # LVGL in the simulation, tests/stubs in tests/. esp_compat is PUBLIC: the
    # headers include esp_compat.h.
    add_library(skin_engine_core
        src/skin_parser.c
        src/skin_color.c
        src/skin_assets.c
        src/skin_catalog.c
    )
    add_library(SimRacing::SkinEngineCore ALIAS skin_engine_core)
    target_include_directories(skin_engine_core PUBLIC include)
    target_link_libraries(skin_engine_core PUBLIC SimRacing::RenderEngineCore SimRacing::EspCompat PRIVATE cjson)
    set_target_properties(skin_engine_core PROPERTIES C_STANDARD 99)

    # Skin loading and widget building: LVGL proper.
    if(TARGET lvgl)
        target_link_libraries(skin_engine_core PUBLIC lvgl)

        add_library(skin_engine
            src/skin_engine.c
            src/skin_builder.c
        )
        add_library(SimRacing::SkinEngine ALIAS skin_engine)
        target_include_directories(skin_engine PUBLIC include)
        target_link_libraries(skin_engine PUBLIC skin_engine_core SimRacing::RenderEngine lvgl)

        # LVGL internal headers (core/, misc/, …) live under src/.
        get_target_property(LVGL_SOURCE_DIR lvgl SOURCE_DIR)
        target_include_directories(skin_engine PRIVATE "${LVGL_SOURCE_DIR}/src")
    endif()
endif()
