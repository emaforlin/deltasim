add_library(config
    config_file.h
    config_file.cpp
)

target_include_directories(config PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# input_names for ParseKeyName()/KeyName(); console for kConsoleSkinNameMax.
target_link_libraries(config PUBLIC common PRIVATE cjson input_names console)
simracing_set_cxx20(config)
