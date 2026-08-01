add_library(telemetry_provider
    telemetry_provider.h
    telemetry_provider.cpp
)
target_include_directories(telemetry_provider PUBLIC ${EXPORTER_ROOT})
target_link_libraries(telemetry_provider PUBLIC core game_provider telemetry_packer serial recorder)
