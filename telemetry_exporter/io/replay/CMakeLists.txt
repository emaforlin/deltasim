add_library(replay
    command_resequencer.h
    command_resequencer.cpp
    trec_player.h
    trec_player.cpp
)
target_include_directories(replay PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# trec_format.h + telemetry_protocol.h; common for LogSink.
target_link_libraries(replay PUBLIC common SimRacing::Protocol)
simracing_set_cxx20(replay)