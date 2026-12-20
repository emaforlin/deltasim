# dash_info: DEVICE_INFO parsing and the "dash: fw ..." status the session
# prints (#122). Portable; tested in tests/exporter/test_dash_info.cpp.
add_library(dash_info
    dash_info.h
    dash_info.cpp
    dash_cert.h
    dash_cert.cpp
)
target_include_directories(dash_info PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(dash_info PUBLIC SimRacing::Protocol)
# Defaulted operator==.
simracing_set_cxx20(dash_info)
