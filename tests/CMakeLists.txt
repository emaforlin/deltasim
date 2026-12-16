# ==============================================================================
# tests/CMakeLists.txt
# ==============================================================================
# Host-side unit tests: the telemetry, render_engine, skin_engine and dash_app
# libraries, and the telemetry exporter's portable libraries. No SDL2, no
# LVGL, no Windows — tests/stubs stands in for ESP-IDF, LVGL and Win32.
#
# Every test links a target its component owns; nothing here lists a component
# source file. Run with:
#   cmake --workflow --preset host-tests
#
# The root project adds this directory when ENABLE_TESTING is on, and it still
# configures on its own:
#   cmake -S tests -B build/tests && cmake --build build/tests
#   ctest --test-dir build/tests --output-on-failure
# ==============================================================================

cmake_minimum_required(VERSION 3.23)
# CXX is needed by the telemetry_exporter tests below; everything else is C.
project(SimRacingDashTests C CXX)

set(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")
include(${REPO_ROOT}/cmake/Dependencies.cmake)
include(${REPO_ROOT}/cmake/ProjectHelpers.cmake)

enable_testing()

simracing_fetch(unity cjson mbedtls)

# After Unity and cJSON, so -Werror reaches only the targets declared below.
option(WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
if(WARNINGS_AS_ERRORS)
    add_compile_options(-Werror)
endif()

# ==============================================================================
# Stubs
# ==============================================================================
# esp_log.h for ESP-IDF, plus libs/esp_compat with its esp_timer_get_time()
# frozen at 0 so the render engine's cost counters keep timings out of the
# tests; lvgl.h (with lvgl_stub.c) for LVGL; windows.h for the Win32
# shared-memory calls.
add_library(host_stubs INTERFACE)
target_include_directories(host_stubs INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/stubs")
# SimRacing::EspCompat is added below, with the libraries; link items resolve
# at generate time.
target_link_libraries(host_stubs INTERFACE SimRacing::EspCompat)
target_compile_definitions(host_stubs INTERFACE ESP_COMPAT_FROZEN_CLOCK)

# ==============================================================================
# Portable libraries (libs/)
# ==============================================================================
# Under the root with the simulation on, these targets already exist, built
# against the real LVGL and the real clock. Otherwise they are added here,
# without LVGL, which leaves only their LVGL-free core targets.
if(NOT TARGET SimRacing::SkinEngineCore)
    include(${REPO_ROOT}/cmake/SharedLibraries.cmake)
    # Its headers include lvgl.h.
    target_link_libraries(skin_engine_core PUBLIC host_stubs)
endif()

# render_engine — built twice, once per debug configuration, against the stubs.
#
# CONFIG_RENDER_ENGINE_DEBUG is not a logging switch: it changes the layout of
# render_engine_t and render_binding_t (see render_engine.h). Building only one
# configuration would leave the other's #if branches — including the no-op
# shims the firmware relies on in release — uncompiled and free to rot. So both
# get built, and render_engine/test_render_bindings.c runs against each. The
# simulation's render_engine can't serve: it has one configuration, a real LVGL
# and a real clock. The sources still come from the component, through its
# render_engine_add_library().
#
# The define is PUBLIC on purpose: the library and every consumer of the header
# must agree on the struct layout, or they silently disagree about field offsets.
function(add_render_engine_stub_lib name)
    render_engine_add_library(${name})
    # lvgl_stub.c tracks screen ownership and the active screen.
    target_sources(${name} PRIVATE stubs/lvgl_stub.c)
    target_link_libraries(${name} PUBLIC host_stubs)
endfunction()

add_render_engine_stub_lib(render_engine_release)

add_render_engine_stub_lib(render_engine_debug)
target_compile_definitions(render_engine_debug PUBLIC CONFIG_RENDER_ENGINE_DEBUG=1)

# ==============================================================================
# Telemetry exporter
# ==============================================================================
# Its portable libraries build on any host. Under the root with the exporter on,
# they already exist; otherwise only they are added (no CLI, no GUI, not even
# on Windows).
if(NOT TARGET telemetry_packer)
    set(EXPORTER_BUILD_APPS OFF)
    add_subdirectory("${REPO_ROOT}/telemetry_exporter" telemetry_exporter)
endif()

# The iRacing provider decodes a shared-memory region that <windows.h> maps.
# This copy builds against tests/stubs/windows.h instead, whose mapping calls
# hand out a synthetic region the test owns: no Windows, no iRacing, no
# hardware.
iracing_provider_add_library(iracing_provider_stubbed)
target_link_libraries(iracing_provider_stubbed PUBLIC host_stubs)

# The ACC provider reads three fixed structs, each mapped by name. The same
# stub hands each name the struct the test registered for it.
acc_provider_add_library(acc_provider_stubbed)
target_link_libraries(acc_provider_stubbed PUBLIC host_stubs)

# preflight_core — the preflight image's verdict, line and pattern (#166). It
# has no ESP-IDF include, so it builds here from its own dual-mode CMakeLists.
add_subdirectory("${REPO_ROOT}/fw/preflight/components/preflight_core" preflight_core)

# ==============================================================================
# Tests
# ==============================================================================
# add_host_test(<name> <source> <libraries>...): one Unity executable, C99 or
# C++20 by the source's extension, registered with CTest.
function(add_host_test name source)
    add_executable(${name} ${source})
    target_link_libraries(${name} PRIVATE ${ARGN} unity)
    if(source MATCHES "\\.cpp$")
        simracing_set_cxx20(${name})
    else()
        set_target_properties(${name} PROPERTIES C_STANDARD 99)
    endif()
    add_test(NAME ${name} COMMAND ${name})
endfunction()

# skin_engine
add_host_test(test_skin_parser  skin_engine/test_skin_parser.c  SimRacing::SkinEngineCore)
add_host_test(test_skin_assets  skin_engine/test_skin_assets.c  SimRacing::SkinEngineCore)
add_host_test(test_skin_catalog skin_engine/test_skin_catalog.c SimRacing::SkinEngineCore)

# render_engine. One bindings source, both configurations.
add_host_test(test_render_formatters       render_engine/test_render_formatters.c SimRacing::RenderEngineCore)
add_host_test(test_render_bindings         render_engine/test_render_bindings.c   render_engine_debug)
add_host_test(test_render_bindings_release render_engine/test_render_bindings.c   render_engine_release)

# led_strip: the LVGL-free fill/colour/blink helpers on the core, then the
# render callback and render_engine_tick() against the stub, both configurations.
add_host_test(test_led_strip                render_engine/test_led_strip.c        SimRacing::RenderEngineCore)
add_host_test(test_led_strip_render         render_engine/test_led_strip_render.c render_engine_debug)
add_host_test(test_led_strip_render_release render_engine/test_led_strip_render.c render_engine_release)

# dash_app — system-command dispatch. Built from the library's own
# dash_app_add_library(), against the engines' LVGL-free cores; the test file
# defines the LVGL half of the engines as recording fakes.
dash_app_add_library(dash_app_faked)
add_host_test(test_dash_app dash_app/test_dash_app.c dash_app_faked)

# protocol: the shared frame builder, the version and the DEVICE_INFO layout.
# The C test feeds built frames to the firmware's consumer; the C++ one checks
# the header as the exporter compiles it.
add_host_test(test_telemetry_frame     protocol/test_telemetry_frame.c         SimRacing::Protocol SimRacing::Telemetry)
add_host_test(test_telemetry_frame_cpp protocol/test_telemetry_frame_cpp.cpp   SimRacing::Protocol)
# protocol: the XFER bulk transfer's packets, layouts and CRC-32 (#124).
add_host_test(test_xfer_protocol       protocol/test_xfer_protocol.c           SimRacing::Protocol SimRacing::Telemetry)

# telemetry
add_host_test(test_telemetry_consumer telemetry/test_telemetry_consumer.c SimRacing::Telemetry)
add_host_test(test_telemetry_xfer_queue telemetry/test_telemetry_xfer_queue.c SimRacing::Telemetry)

# fw_update: the bulk-transfer state machine over a RAM fake sink, and its SHA-256 (#124).
add_host_test(test_xfer_sha256 fw_update/test_xfer_sha256.c SimRacing::FwUpdateCore)
add_host_test(test_fw_update   fw_update/test_fw_update.c   SimRacing::FwUpdateCore)
add_host_test(test_fw_update_cert_sink fw_update/test_fw_update_cert_sink.c SimRacing::FwUpdateCore)

# cert_store: the device certificate's store over a RAM fake backend (#161).
add_host_test(test_cert_store cert_store/test_cert_store.c SimRacing::CertStoreCore)

# The firmware never erases NVS or regenerates its keys by itself (#161).
add_test(NAME check_no_nvs_erase
    COMMAND ${CMAKE_COMMAND} -DREPO_ROOT=${REPO_ROOT} -P ${CMAKE_CURRENT_SOURCE_DIR}/guards/check_no_nvs_erase.cmake)

# license: the device certificate check, with a fake verifier (#162).
add_host_test(test_license license/test_license.c SimRacing::LicenseCore)

# license with the real verifier: mbedTLS against deltasim-web's golden vectors (#162).
# SharedLibraries has run by now, so license_core exists.
license_add_mbedtls_library(license_mbedtls)
include(${REPO_ROOT}/libs/license/vectors/license_vectors.cmake)
add_host_test(test_license_vectors license/test_license_vectors.c license_mbedtls)
license_add_golden_vectors(test_license_vectors ${CMAKE_CURRENT_SOURCE_DIR}/license/golden-vectors.json)

# The certificate is input from outside: ASan proves the check reads no byte outside it (#162).
if(ASAN)
    foreach(t license_core license_mbedtls test_license test_license_vectors)
        target_compile_options(${t} PRIVATE -fsanitize=address -fno-omit-frame-pointer)
    endforeach()
    foreach(t test_license test_license_vectors)
        target_link_options(${t} PRIVATE -fsanitize=address)
    endforeach()
endif()

# preflight: the diagnostic image's verdict, result line and test pattern (#166).
add_host_test(test_preflight_report  preflight/test_preflight_report.c  SimRacing::PreflightCore)
add_host_test(test_preflight_pattern preflight/test_preflight_pattern.c SimRacing::PreflightCore)

# telemetry_exporter: iRacing provider
add_host_test(test_iracing_yaml     exporter/test_iracing_yaml.cpp     iracing_provider_stubbed)
add_host_test(test_iracing_provider exporter/test_iracing_provider.cpp iracing_provider_stubbed)

# telemetry_exporter: ACC provider. The packer is linked too, so a test can
# follow a raw ACC value to what goes on the wire.
add_host_test(test_acc_provider exporter/test_acc_provider.cpp acc_provider_stubbed telemetry_packer)

# telemetry_exporter: packet packer. Linking the firmware's consumer lets the
# tests feed a packed frame straight into its parser — the only place the host
# and dash halves of the protocol are checked against each other.
add_host_test(test_telemetry_packer exporter/test_telemetry_packer.cpp telemetry_packer SimRacing::Telemetry)

# telemetry_exporter: .trec recordings. Written by the exporter's Recorder, read
# back with the reader tools/telemetry_replay uses (libs/protocol/trec_format.h).
add_host_test(test_trec_format exporter/test_trec_format.cpp recorder)

# telemetry_exporter: what the dash sends back (#122) — its log lines and its
# frames, split apart on one serial stream.
add_host_test(test_dash_stream_reader exporter/test_dash_stream_reader.cpp dash_stream_reader)
add_host_test(test_dash_info          exporter/test_dash_info.cpp          dash_info)

# telemetry_exporter: update-fw (#125). The image check, then the sender against an
# in-memory dash that is the firmware's own code: its consumer and libs/fw_update.
add_host_test(test_firmware_image  exporter/test_firmware_image.cpp  firmware_xfer)
add_host_test(test_firmware_sender exporter/test_firmware_sender.cpp
    firmware_xfer SimRacing::FwUpdateCore SimRacing::Telemetry)

# telemetry_exporter: stdin console. The tests pack what it parses and feed that
# to the firmware's consumer: console line in, dash command out.
add_host_test(test_console_commands exporter/test_console_commands.cpp
    console telemetry_packer SimRacing::Telemetry)

# telemetry_exporter: screen bindings (key names, press detection) and binding
# capture. Only the platform-free half: reading the keys stays Windows-only.
add_host_test(test_input_names      exporter/test_input_names.cpp      input_names)
add_host_test(test_capture_detector exporter/test_capture_detector.cpp input_names)

# telemetry_exporter: settings file. cJSON plus std::filesystem; only
# DefaultConfigPath() looks at the platform, so the whole load/save path runs
# here, real files included.
add_host_test(test_config_file exporter/test_config_file.cpp config console)

# telemetry_exporter: car -> skin switching (key building, lookup, change detection).
add_host_test(test_car_skin_map exporter/test_car_skin_map.cpp config console)

# telemetry_exporter: GUI helpers. The GUI itself needs SDL2 and Windows; the
# log hand-over between the session's thread and the GUI's, and the
# frames-per-second meter, are plain C++.
add_host_test(test_log_buffer exporter/test_log_buffer.cpp log_buffer)
add_host_test(test_rate_meter exporter/test_rate_meter.cpp log_buffer)

# telemetry_exporter: the firmware offer (#128) — version order and policy, the
# manifest, the download's checks and the background check over a fake HTTP client.
add_host_test(test_firmware_policy exporter/test_firmware_policy.cpp updater)
add_host_test(test_firmware_manifest exporter/test_firmware_manifest.cpp updater)
add_host_test(test_firmware_download exporter/test_firmware_download.cpp updater)
