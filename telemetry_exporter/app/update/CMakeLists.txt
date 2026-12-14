# updater: the firmware offer (#128). Manifest, version order, policy, the
# download's checks and the background check. Portable: no <windows.h>.
add_library(updater
    semver.h semver.cpp
    firmware_policy.h firmware_policy.cpp
    firmware_manifest.h firmware_manifest.cpp
    update_args.h update_args.cpp
)
target_include_directories(updater PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# firmware_xfer (PRIVATE until the download lands): kFirmwareSlotSize.
target_link_libraries(updater
    PUBLIC common dash_info SimRacing::Protocol
    PRIVATE cjson firmware_xfer
)
simracing_set_cxx20(updater)
