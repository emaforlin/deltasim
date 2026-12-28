# telemetry_exporter_gui — Dear ImGui on SDL2's renderer (#56).
#
# Optional: without SDL2 the CLI still builds, with a warning. SDL2 comes from
# vcpkg's x64-mingw-static triplet, as for the simulation; point SDL2_DIR at
# <vcpkg>/installed/x64-mingw-static/share/sdl2, as a -D or an environment
# variable (find_package reads both).

# The log hand-over between the session's thread and the GUI's, plus the
# header-only rate_meter.h: plain C++, so they build (and are tested) anywhere.
add_library(log_buffer
    log_buffer.h
    log_buffer.cpp
    rate_meter.h
)
target_include_directories(log_buffer PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# common puts EXPORTER_ROOT on the include path for "common/log_sink.h".
target_link_libraries(log_buffer PUBLIC common PRIVATE Threads::Threads)
simracing_set_cxx20(log_buffer)

option(EXPORTER_BUILD_GUI "Build telemetry_exporter_gui (needs SDL2)" ON)
if(NOT EXPORTER_BUILD_APPS OR NOT EXPORTER_BUILD_GUI)
    return()
endif()

find_package(SDL2 CONFIG QUIET)
if(NOT TARGET SDL2::SDL2-static OR NOT TARGET SDL2::SDL2main)
    message(WARNING "SDL2 (static) not found, so telemetry_exporter_gui is not built. "
                    "Set SDL2_DIR to <vcpkg>/installed/x64-mingw-static/share/sdl2.")
    return()
endif()

simracing_fetch(imgui)  # no CMakeLists upstream: this only downloads

add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl2.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer2.cpp
    ${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp  # InputText on std::string
)
target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends ${imgui_SOURCE_DIR}/misc/cpp)
target_link_libraries(imgui PUBLIC SDL2::SDL2-static)
# Not our code: keep its warnings out of the exporter's build output.
target_compile_options(imgui PRIVATE -w)

add_executable(telemetry_exporter_gui WIN32
    main_gui.cpp
    gui_app.cpp
    file_dialog.cpp
)

simracing_set_cxx20(telemetry_exporter_gui)

target_link_libraries(telemetry_exporter_gui
    PRIVATE
    log_buffer
    session
    config
    platform
    updater
    imgui
    SDL2::SDL2main
    comdlg32  # the Save As dialog
)

# Fully static, MinGW runtime included, so the exe starts from Explorer on a
# machine without MinGW on PATH.
target_link_options(telemetry_exporter_gui PRIVATE -static)
