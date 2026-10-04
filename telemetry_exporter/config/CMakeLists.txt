add_library(config
    config_file.h
    config_file.cpp
)

target_include_directories(config PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# input for ParseKeyName()/KeyName(); console for kConsoleSkinNameMax.
target_link_libraries(config PUBLIC core PRIVATE cjson input console)

# cJSON's CMakeLists does not export include dirs on its target.
get_target_property(CJSON_SOURCE_DIR cjson SOURCE_DIR)
target_include_directories(config PRIVATE "${CJSON_SOURCE_DIR}")

set_target_properties(config PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
