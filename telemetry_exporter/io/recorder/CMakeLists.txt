add_library(recorder
    recorder.h
    recorder.cpp
)

target_include_directories(recorder PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

# trec_format.h: the file format, shared with tools/telemetry_replay.
target_link_libraries(recorder PUBLIC SimRacing::Protocol)
