idf_component_register(SRCS "skin_engine.c"
                    INCLUDE_DIRS "include"
                    REQUIRES 
                        render_engine 
                        esp_common
                        cjson
                        )
