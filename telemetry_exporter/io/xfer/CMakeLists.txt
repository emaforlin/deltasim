# firmware_xfer: the host's side of a firmware update over XFER (#125). The image
# check and FirmwareSender, which drives the transfer through an XferLink; the
# session adapts its Serial to it. Portable: tests/exporter/ runs the sender
# against the firmware's own consumer and libs/fw_update.
add_library(firmware_xfer
    xfer_link.h
    firmware_image.h
    firmware_image.cpp
    firmware_sender.h
    firmware_sender.cpp
)
target_include_directories(firmware_xfer PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# common: LogSink and the EXPORTER_ROOT include path. SimRacing::FwUpdateCore for
# xfer_sha256, the SHA-256 the dash checks BEGIN's digest with: one implementation
# on both ends.
target_link_libraries(firmware_xfer
    PUBLIC common dash_stream_reader SimRacing::Protocol
    PRIVATE SimRacing::FwUpdateCore
)
simracing_set_cxx20(firmware_xfer)
