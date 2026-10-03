add_library(session
    exporter_session.h
    exporter_session.cpp
    session_runner.h
    session_runner.cpp
)

target_include_directories(session PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(session
    PUBLIC
    core
    console
    input
    PRIVATE
    game_provider
    telemetry_provider
    acc_provider
    iracing_provider
    telemetry_packer
    serial
    recorder
)

# std::jthread / std::stop_token.
set_target_properties(session PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
