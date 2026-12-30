add_library(config
    config_file.h
    config_file.cpp
    config_patch.h
    config_patch.cpp
    car_skin_map.h
    car_skin_map.cpp
)

target_include_directories(config PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# input_names for ParseKeyName()/KeyName(); console for kConsoleSkinNameMax and
# MakeSetSkin(), which car_skin_map.h exposes (PendingCommand).
target_link_libraries(config PUBLIC common console PRIVATE cjson input_names)
simracing_set_cxx20(config)
