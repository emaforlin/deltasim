# Key and button names, and capture_detector.h: platform-free.
add_library(input_names
    input_names.h
    input_names.cpp
    capture_detector.h
)

target_include_directories(input_names PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# core puts EXPORTER_ROOT on the include path for "input/…" includes.
target_link_libraries(input_names PUBLIC core)
simracing_set_cxx20(input_names)

# Reading the keys and wheel buttons: GetAsyncKeyState() and joyGetPosEx().
if(NOT EXPORTER_BUILD_APPS)
    return()
endif()

add_library(input
    input_bindings.h
    input_bindings.cpp
)

# console for PendingCommand; core puts EXPORTER_ROOT on the include path for
# "console/console_commands.h"; platform for the joystick reads; winmm for
# joyGetNumDevs().
target_link_libraries(input PUBLIC input_names console core PRIVATE platform winmm)
simracing_set_cxx20(input)
