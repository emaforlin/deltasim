add_library(platform
    devices.h
    devices.cpp
    processes.h
    processes.cpp
    utf8.h
)

target_include_directories(platform PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# common puts EXPORTER_ROOT on the include path for "app/input/capture_detector.h";
# setupapi for the COM port list, winmm for joysticks; the process list
# (processes.cpp) is kernel32, which every exe links.
target_link_libraries(platform PUBLIC common PRIVATE setupapi winmm)

# std::countr_zero in capture_detector.h.
simracing_set_cxx20(platform)
