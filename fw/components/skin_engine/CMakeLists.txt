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
    file(GLOB SKIN_ENGINE_SRCS "src/*.c")
    add_library(skin_engine ${SKIN_ENGINE_SRCS})
    add_library(SimRacing::SkinEngine ALIAS skin_engine)
    target_include_directories(skin_engine PUBLIC include)
    target_link_libraries(skin_engine PUBLIC lvgl SimRacing::RenderEngine cjson)

    # cJSON's CMakeLists does not export include dirs on its target.
    get_target_property(CJSON_SOURCE_DIR cjson SOURCE_DIR)
    target_include_directories(skin_engine PRIVATE "${CJSON_SOURCE_DIR}")

    # LVGL internal headers (core/, misc/, …) live under src/.
    get_target_property(LVGL_SOURCE_DIR lvgl SOURCE_DIR)
    target_include_directories(skin_engine PRIVATE "${LVGL_SOURCE_DIR}/src")
endif()
