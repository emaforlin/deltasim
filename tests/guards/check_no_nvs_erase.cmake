# The firmware never erases NVS or regenerates its keys by itself (#161): an erase
# deletes the licence, and on a hardened dash an erase of nvs_keys is permanent.
# Run as: cmake -DREPO_ROOT=<root> -P check_no_nvs_erase.cmake
if(NOT REPO_ROOT)
    message(FATAL_ERROR "check_no_nvs_erase: REPO_ROOT is not set")
endif()

file(GLOB_RECURSE sources
    "${REPO_ROOT}/fw/*.c" "${REPO_ROOT}/fw/*.h"
    "${REPO_ROOT}/libs/*.c" "${REPO_ROOT}/libs/*.h")

set(scanned 0)
set(found "")
foreach(f IN LISTS sources)
    if(f MATCHES "/(build[^/]*|managed_components)/")
        continue()
    endif()
    math(EXPR scanned "${scanned} + 1")
    file(STRINGS "${f}" hits REGEX "(nvs_flash_erase[A-Za-z0-9_]*|nvs_erase_all|nvs_flash_generate_keys[A-Za-z0-9_]*)[ \t]*\\(")
    foreach(h IN LISTS hits)
        string(APPEND found "  ${f}: ${h}\n")
    endforeach()
endforeach()

if(scanned LESS 20)
    message(FATAL_ERROR "check_no_nvs_erase: only ${scanned} files scanned, the glob is wrong")
endif()
if(found)
    message(FATAL_ERROR "check_no_nvs_erase: NVS erase or key generation in the firmware sources:\n${found}")
endif()
message(STATUS "check_no_nvs_erase: ${scanned} files scanned, none erases NVS")
