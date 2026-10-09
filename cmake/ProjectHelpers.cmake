# ==============================================================================
# ProjectHelpers.cmake — small functions shared by the root, tests/ and
# telemetry_exporter/
# ==============================================================================

include_guard(GLOBAL)

# C++20 without GNU extensions, for each target given — the exporter and its
# tests.
function(simracing_set_cxx20)
    set_target_properties(${ARGN} PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
endfunction()
