# Dual-mode CMakeLists.txt for license: the device certificate check (#162) over
# an injected signature verifier, with no ESP-IDF API and no logging.
# - With ESP-IDF (IDF_PATH is defined): an IDF component. fw/main/license_port.c
#   reads the MAC and wires in the keys and the mbedTLS verifier.
# - With desktop CMake: license_core, which tests/license/ drives with a fake
#   verifier; license_add_mbedtls_library() adds the real one.

if(DEFINED IDF_PATH)
    # ── ESP-IDF component mode ─────────────────────────────────────────────────
    idf_component_register(
        SRCS "license.c" "license_keys.c" "license_mbedtls.c"
        INCLUDE_DIRS "include"
        PRIV_REQUIRES mbedtls
    )
else()
    # ── Desktop CMake mode ─────────────────────────────────────────────────────
    cmake_minimum_required(VERSION 3.23)

    project(License VERSION 1.0.0 LANGUAGES C)

    add_library(license_core)
    add_library(SimRacing::LicenseCore ALIAS license_core)

    target_sources(license_core
        PRIVATE
            license.c
            license_keys.c
        PUBLIC
            FILE_SET HEADERS
            BASE_DIRS include
            FILES include/license.h include/license_keys.h
    )

    target_include_directories(license_core
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:include>
    )

    # The desktop has no Kconfig: the test key is trusted, as in a bench build.
    target_compile_definitions(license_core PRIVATE CONFIG_LICENSE_TRUST_TEST_KEY=1)

    set_target_properties(license_core PROPERTIES
        C_STANDARD 99
        VERSION ${PROJECT_VERSION}
    )
endif()

# The real verifier, on the desktop: a function, as render_engine_add_library() is,
# because MbedTLS::mbedcrypto only exists once tests/ has fetched it.
if(NOT DEFINED IDF_PATH)
    function(license_add_mbedtls_library name)
        add_library(${name} STATIC "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/license_mbedtls.c")
        target_include_directories(${name} PUBLIC "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/include")
        target_link_libraries(${name} PUBLIC license_core PRIVATE MbedTLS::mbedcrypto)
        set_target_properties(${name} PROPERTIES C_STANDARD 99)
    endfunction()
endif()
