# dash_info: DEVICE_INFO parsing and the "dash: fw ..." status the session
# prints (#122). Portable; tested in tests/exporter/test_dash_info.cpp.
add_library(dash_info
    dash_info.h
    dash_info.cpp
)
target_include_directories(dash_info PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(dash_info PUBLIC SimRacing::Protocol)
# Defaulted operator==.
simracing_set_cxx20(dash_info)

# dash_finder: port "auto" (#229). Portable: the ports and the clock are injected;
# platform/devices.h is included for ComPortInfo only. Tested in
# tests/exporter/test_dash_finder.cpp.
add_library(dash_finder
    dash_finder.h
    dash_finder.cpp
)
target_include_directories(dash_finder PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(dash_finder PUBLIC common dash_info dash_stream_reader PRIVATE telemetry_packer)
simracing_set_cxx20(dash_finder)
