# Refuses to configure the preflight image with any option that could burn an eFuse
# or leave a trace on the chip (#166). An allow-list on purpose: a security option that
# a later ESP-IDF adds is refused too. It runs at configure time, so no target exists
# yet and not even the bootloader is built.
set(_watched "^CONFIG_(SECURE_|NVS_ENCRYPTION|NVS_SEC_KEY_|BOOTLOADER_APP_ANTI_ROLLBACK|BOOTLOADER_EFUSE_|BOOT_ROM_LOG_|EFUSE_)")
set(_harmless CONFIG_SECURE_BOOT_V2_RSA_SUPPORTED CONFIG_SECURE_BOOT_V2_PREFERRED
    CONFIG_SECURE_ROM_DL_MODE_ENABLED CONFIG_BOOT_ROM_LOG_ALWAYS_ON CONFIG_EFUSE_MAX_BLK_LEN)
idf_build_get_property(_sdkconfig_cmake SDKCONFIG_CMAKE)
include("${_sdkconfig_cmake}")
set(_found "")
foreach(_c IN LISTS CONFIGS_LIST)
    if(_c MATCHES "${_watched}" AND NOT _c IN_LIST _harmless AND NOT "${${_c}}" STREQUAL "")
        list(APPEND _found "${_c}")
    endif()
endforeach()
if(_found)
    list(JOIN _found " " _found)
    message(FATAL_ERROR "preflight: refusing to build with security options: ${_found}")
endif()
