# Dual-mode CMakeLists.txt for the telemetry wire protocol: telemetry_protocol.h,
# header-only. The firmware's telemetry consumer and the exporter's packer both
# build against it, so the two halves of the protocol can't drift.
#
# No project() and no languages: the exporter, a C++-only project, adds this
# directory on its own.

if(DEFINED IDF_PATH)
    idf_component_register(INCLUDE_DIRS ".")
else()
    add_library(protocol INTERFACE)
    add_library(SimRacing::Protocol ALIAS protocol)
    target_include_directories(protocol INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")
endif()
