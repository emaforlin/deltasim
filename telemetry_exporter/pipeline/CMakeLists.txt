# TelemetryPump — the poll → normalize → pack → send loop that drives one tick.
# It is not a game provider (that is providers/), which is what the old
# telemetry_provider/ name suggested.
add_library(telemetry_pump
    telemetry_pump.h
    telemetry_pump.cpp
)
target_include_directories(telemetry_pump PUBLIC ${EXPORTER_ROOT})
target_link_libraries(telemetry_pump PUBLIC common game_provider telemetry_packer serial recorder)
