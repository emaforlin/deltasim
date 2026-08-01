# Standalone dev/test utilities. POSIX-only (uses nanosleep, raw fopen on
# device paths) — not part of the firmware/simulation/exporter product build.

if(UNIX)
    add_executable(telemetry_replay telemetry_replay.c)
    set_target_properties(telemetry_replay PROPERTIES
        C_STANDARD 99
        C_STANDARD_REQUIRED ON
    )
endif()
