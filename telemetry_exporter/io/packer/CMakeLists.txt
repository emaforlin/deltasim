add_library(telemetry_packer
    telemetry_packer.h
    telemetry_packer.cpp
)

target_include_directories(telemetry_packer PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(telemetry_packer PUBLIC common SimRacing::Protocol)
