add_library(recorder
    recorder.h
    recorder.cpp
)

target_include_directories(recorder PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
