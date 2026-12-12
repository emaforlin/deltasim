# Dual-mode CMakeLists.txt for cert_store: where the device certificate is kept,
# behind an injected backend, with no ESP-IDF API beyond esp_err_t.
# - With ESP-IDF (IDF_PATH is defined): an IDF component. Only fw/main/ calls
#   the NVS API, through the backend it registers (cert_store_nvs.c).
# - With desktop CMake: cert_store_core, which tests/cert_store/ drives with a
#   RAM fake backend.

if(DEFINED IDF_PATH)
    # ── ESP-IDF component mode ─────────────────────────────────────────────────
    idf_component_register(
        SRCS "cert_store.c"
        INCLUDE_DIRS "include"
    )
else()
    # ── Desktop CMake mode ─────────────────────────────────────────────────────
    cmake_minimum_required(VERSION 3.23)

    project(CertStore VERSION 1.0.0 LANGUAGES C)

    add_library(cert_store_core)
    add_library(SimRacing::CertStoreCore ALIAS cert_store_core)

    target_sources(cert_store_core
        PRIVATE
            cert_store.c
        PUBLIC
            FILE_SET HEADERS
            BASE_DIRS include
            FILES include/cert_store.h
    )

    target_include_directories(cert_store_core
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:include>
    )

    # PUBLIC: cert_store.h includes esp_compat.h off-target.
    target_link_libraries(cert_store_core PUBLIC SimRacing::EspCompat)

    set_target_properties(cert_store_core PROPERTIES
        C_STANDARD 99
        VERSION ${PROJECT_VERSION}
    )
endif()
