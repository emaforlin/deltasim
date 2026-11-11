# The types every group here shares: NormalizedTelemetry (the canonical
# in-process telemetry struct), ExporterConfig and LogSink. Headers only, so
# this is an INTERFACE target whose one job is to put EXPORTER_ROOT on the
# include path — which is also what lets every group include the others by
# directory prefix ("providers/common/game_provider.h", "io/serial/serial.h", …).
add_library(common INTERFACE)
target_include_directories(common INTERFACE ${EXPORTER_ROOT})
# NormalizedTelemetry names the wire's "no value" sentinels (TELEM_*_NONE), so
# a provider writes TELEM_FLOAT_NONE rather than its own NaN.
target_link_libraries(common INTERFACE SimRacing::Protocol)
