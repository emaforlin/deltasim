add_library(platform
    devices.h
    devices.cpp
)

target_include_directories(platform PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# core puts EXPORTER_ROOT on the include path for "input/capture_detector.h";
# setupapi for the COM port list, winmm for joysticks.
target_link_libraries(platform PUBLIC core PRIVATE setupapi winmm)

# std::countr_zero in capture_detector.h.
set_target_properties(platform PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
