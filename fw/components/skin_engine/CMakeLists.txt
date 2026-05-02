idf_component_register(SRC_DIRS "src"
                    INCLUDE_DIRS "include"
                    REQUIRES 
                        render_engine
                        esp_common
                        json
                        lvgl
                        lvgl_port
                    )
