# dash_stream_reader: portable, splits what the dash sends into frames and log
# lines (#122); tested on the host. serial: the Win32 COM port, Windows only.
add_library(dash_stream_reader
    dash_stream_reader.h
    dash_stream_reader.cpp
)
target_include_directories(dash_stream_reader PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(dash_stream_reader PUBLIC SimRacing::Protocol)
simracing_set_cxx20(dash_stream_reader)

if(NOT EXPORTER_BUILD_APPS)
    return()
endif()

add_library(serial
    serial.h
    serial.cpp
)

target_include_directories(serial PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
