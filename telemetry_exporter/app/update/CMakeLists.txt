# The public half of the release key, compiled in: what a downloaded firmware must
# be signed with (#224). A bench build can name another one.
get_filename_component(_release_key_default "${EXPORTER_ROOT}/../fw/release_key.pub.pem" ABSOLUTE)
set(EXPORTER_RELEASE_KEY "${_release_key_default}" CACHE FILEPATH
    "PEM public key the exporter checks downloaded firmware with")
if(NOT EXISTS "${EXPORTER_RELEASE_KEY}" OR IS_DIRECTORY "${EXPORTER_RELEASE_KEY}")
    message(FATAL_ERROR "The release public key ${EXPORTER_RELEASE_KEY} does not exist (EXPORTER_RELEASE_KEY).")
endif()
file(READ "${EXPORTER_RELEASE_KEY}" RELEASE_KEY_PEM)
if(NOT RELEASE_KEY_PEM MATCHES "-----BEGIN PUBLIC KEY-----" OR RELEASE_KEY_PEM MATCHES "PRIVATE KEY")
    message(FATAL_ERROR "${EXPORTER_RELEASE_KEY} is not a PEM public key (EXPORTER_RELEASE_KEY).")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${EXPORTER_RELEASE_KEY}")
configure_file(release_key.cpp.in "${CMAKE_CURRENT_BINARY_DIR}/release_key.cpp" @ONLY)

# mbedtls_rsa_verify: the part of Mbed TLS that reads a PEM public key and checks
# an RSA-PSS signature; mbedtls_config.h turns the rest off.
set(_mbedtls_sources
    asn1parse asn1write base64 bignum bignum_core constant_time md oid pem pk pk_wrap
    pkparse platform platform_util rsa rsa_alt_helpers sha256
)
list(TRANSFORM _mbedtls_sources PREPEND "${mbedtls_SOURCE_DIR}/library/")
list(TRANSFORM _mbedtls_sources APPEND ".c")
add_library(mbedtls_rsa_verify STATIC ${_mbedtls_sources})
target_include_directories(mbedtls_rsa_verify SYSTEM PUBLIC ${mbedtls_SOURCE_DIR}/include)
target_compile_definitions(mbedtls_rsa_verify
    PUBLIC MBEDTLS_CONFIG_FILE="${CMAKE_CURRENT_SOURCE_DIR}/mbedtls_config.h"
)
# Not our code: keep its warnings out of the exporter's build output.
target_compile_options(mbedtls_rsa_verify PRIVATE -w)

# updater: the firmware offer (#128). Manifest, version order, policy, the
# download's checks and the background check. Portable: no Win32 headers.
add_library(updater
    semver.h semver.cpp
    firmware_policy.h firmware_policy.cpp
    firmware_manifest.h firmware_manifest.cpp
    firmware_releases.h firmware_releases.cpp
    update_args.h update_args.cpp
    http_client.h
    firmware_download.h firmware_download.cpp
    firmware_signature.h firmware_signature.cpp
    firmware_updater.h firmware_updater.cpp
    release_key.h ${CMAKE_CURRENT_BINARY_DIR}/release_key.cpp
)
target_include_directories(updater PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(updater
    PUBLIC common dash_info firmware_xfer SimRacing::Protocol
    PRIVATE cjson mbedtls_rsa_verify SimRacing::FwUpdateCore Threads::Threads
)
simracing_set_cxx20(updater)
