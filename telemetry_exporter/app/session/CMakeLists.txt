add_library(session
    exporter_session.h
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
    PRIVATE
    config
    game_provider
    telemetry_pump
    acc_provider
    ac1_provider
    iracing_provider
    platform
    telemetry_packer
    serial
    recorder
)

# std::jthread / std::stop_token.
simracing_set_cxx20(session)
