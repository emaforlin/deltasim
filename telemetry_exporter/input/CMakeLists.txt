add_library(input
    input_names.h
    input_names.cpp
    input_bindings.h
    input_bindings.cpp
)

target_include_directories(input PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# console for PendingCommand; core puts EXPORTER_ROOT on the include path for
# "console/console_commands.h"; winmm for joyGetPosEx().
target_link_libraries(input PUBLIC console core PRIVATE winmm)

set_target_properties(input PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
