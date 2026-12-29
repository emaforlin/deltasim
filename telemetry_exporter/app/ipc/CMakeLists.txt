# --ipc (#230): the messages and the server behind them. Portable: no
# Win32 headers. platform/devices.h is included for its plain structs; platform
# itself is not linked.
add_library(ipc
    ipc_protocol.h
    ipc_protocol.cpp
    ipc_backend.h
    ipc_server.h
    ipc_server.cpp
)
target_include_directories(ipc PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ipc
    PUBLIC common config console dash_info input_names log_buffer updater
    PRIVATE cjson
)
simracing_set_cxx20(ipc)
