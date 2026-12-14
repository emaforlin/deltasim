# updater: the firmware offer (#128). Manifest, version order, policy, the
# download's checks and the background check. Portable: no Win32 headers.
add_library(updater
    semver.h semver.cpp
    firmware_policy.h firmware_policy.cpp
    firmware_manifest.h firmware_manifest.cpp
    update_args.h update_args.cpp
    http_client.h
    firmware_download.h firmware_download.cpp
    firmware_updater.h firmware_updater.cpp
)
target_include_directories(updater PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(updater
    PUBLIC common dash_info firmware_xfer SimRacing::Protocol
    PRIVATE cjson SimRacing::FwUpdateCore Threads::Threads
)
simracing_set_cxx20(updater)
