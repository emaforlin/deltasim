# license_vectors.cmake — turns deltasim-web's golden-vectors.json (#146) into a C
# table (license_golden_vectors.h) at configure time, for the host tests and the
# board's FW_LICENSE_SELFTEST image. Nothing generated is committed.
#
#   include(.../libs/license/vectors/license_vectors.cmake)
#   license_add_golden_vectors(<target> <path to golden-vectors.json>)

include_guard(GLOBAL)

if(CMAKE_VERSION VERSION_LESS 3.19)
    message(FATAL_ERROR "license vectors: string(JSON) needs CMake 3.19, this is ${CMAKE_VERSION}")
endif()

set(_LICENSE_VECTORS_DIR "${CMAKE_CURRENT_LIST_DIR}")

# "0011aa" -> "0x00, 0x11, 0xaa"
function(_license_hex_to_c hex bytes out_var)
    string(LENGTH "${hex}" _len)
    math(EXPR _want "${bytes} * 2")
    if(NOT _len EQUAL _want OR NOT hex MATCHES "^[0-9a-f]+$")
        message(FATAL_ERROR "license vectors: '${hex}' is not ${bytes} bytes of lowercase hex")
    endif()
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1, " _c "${hex}")
    string(REGEX REPLACE ", $" "" _c "${_c}")
    set(${out_var} "${_c}" PARENT_SCOPE)
endfunction()

function(license_add_golden_vectors target json_path)
    file(READ "${json_path}" _json)
    get_filename_component(_json_name "${json_path}" NAME)

    set(_keys "")
    string(JSON _key_count LENGTH "${_json}" keys)
    math(EXPR _key_last "${_key_count} - 1")
    foreach(_i RANGE ${_key_last})
        string(JSON _id GET "${_json}" keys ${_i} key_id)
        string(JSON _pub GET "${_json}" keys ${_i} public_key)
        _license_hex_to_c("${_pub}" 65 _pub_c)
        string(APPEND _keys "    {.key_id = ${_id}, .public_key = {${_pub_c}}},\n")
    endforeach()

    set(_vectors "")
    string(JSON _vec_count LENGTH "${_json}" vectors)
    math(EXPR _vec_last "${_vec_count} - 1")
    foreach(_i RANGE ${_vec_last})
        string(JSON _name GET "${_json}" vectors ${_i} name)
        string(JSON _expected GET "${_json}" vectors ${_i} expected)
        string(JSON _cert GET "${_json}" vectors ${_i} certificate)
        _license_hex_to_c("${_cert}" 108 _cert_c)
        set(_entry "    {\n        .name = \"${_name}\",\n        .expected = \"${_expected}\",\n        .certificate = {${_cert_c}},\n")
        string(JSON _fields ERROR_VARIABLE _nofields GET "${_json}" vectors ${_i} fields)
        if(_nofields STREQUAL "NOTFOUND")
            string(JSON _version GET "${_json}" vectors ${_i} fields version)
            string(JSON _key_id GET "${_json}" vectors ${_i} fields key_id)
            string(JSON _mac GET "${_json}" vectors ${_i} fields mac)
            string(JSON _lid GET "${_json}" vectors ${_i} fields license_id)
            string(JSON _uid GET "${_json}" vectors ${_i} fields user_id)
            string(JSON _issued GET "${_json}" vectors ${_i} fields issued_at)
            _license_hex_to_c("${_mac}" 6 _mac_c)
            _license_hex_to_c("${_lid}" 16 _lid_c)
            _license_hex_to_c("${_uid}" 16 _uid_c)
            string(APPEND _entry "        .has_fields = true,\n        .fields = {\n"
                "            .version = ${_version},\n            .key_id = ${_key_id},\n"
                "            .mac = {${_mac_c}},\n            .license_id = {${_lid_c}},\n"
                "            .user_id = {${_uid_c}},\n            .issued_at = ${_issued}u,\n        },\n")
        endif()
        string(APPEND _entry "    },\n")
        string(APPEND _vectors "${_entry}")
    endforeach()

    set(LICENSE_VECTORS_JSON_NAME "${_json_name}")
    set(LICENSE_VECTORS_KEYS "${_keys}")
    set(LICENSE_VECTORS_VECTORS "${_vectors}")
    file(CONFIGURE
        OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${target}_golden_vectors.c"
        CONTENT [=[
/* Generated from @LICENSE_VECTORS_JSON_NAME@ by libs/license/vectors/license_vectors.cmake. Do not edit. */
#include "license_golden_vectors.h"

const license_key_t license_golden_keys[] = {
@LICENSE_VECTORS_KEYS@};
const size_t license_golden_key_count = sizeof license_golden_keys / sizeof license_golden_keys[0];

const license_golden_vector_t license_golden_vectors[] = {
@LICENSE_VECTORS_VECTORS@};
const size_t license_golden_vector_count = sizeof license_golden_vectors / sizeof license_golden_vectors[0];
]=]
        @ONLY)
    target_sources(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/${target}_golden_vectors.c")
    target_include_directories(${target} PRIVATE "${_LICENSE_VECTORS_DIR}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${json_path}")
endfunction()
