# Standalone dev/test utilities. POSIX-only (uses nanosleep, raw fopen on
# device paths) — not part of the firmware/simulation/exporter product build.

# telemetry_replay reads .trec files with libs/protocol/trec_format.h. Without
# the simulation or the exporter nothing has added libs/protocol yet; the binary
# dir is the one cmake/SharedLibraries.cmake uses, which then skips it.
if(UNIX)
    if(NOT TARGET SimRacing::Protocol)
        add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../libs/protocol" "${CMAKE_BINARY_DIR}/libs/protocol")
    endif()

    add_executable(telemetry_replay telemetry_replay.c)
    target_link_libraries(telemetry_replay PRIVATE SimRacing::Protocol)
    set_target_properties(telemetry_replay PROPERTIES
        C_STANDARD 99
        C_STANDARD_REQUIRED ON
    )
endif()
