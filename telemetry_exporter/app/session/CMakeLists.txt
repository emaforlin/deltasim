add_library(session
    exporter_session.h
    session_status.h
    exporter_session.cpp
    session_runner.h
    session_runner.cpp
)

target_include_directories(session PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(session
    PUBLIC
    common
    console
    input
    dash_info
    dash_stream_reader
    PRIVATE
    config
    game_provider
    telemetry_pump
    acc_provider
    iracing_provider
    telemetry_packer
    serial
    recorder
    firmware_xfer
    dash_finder
    platform
)

# std::jthread / std::stop_token.
simracing_set_cxx20(session)
