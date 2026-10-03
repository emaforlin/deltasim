# telemetry_exporter_gui — Dear ImGui on SDL2's renderer (#56).
#
# Optional: without SDL2 the CLI still builds, with a warning. SDL2 comes from
# vcpkg's x64-mingw-static triplet, as for the simulation; point SDL2_DIR at
# <vcpkg>/installed/x64-mingw-static/share/sdl2 (the Makefile passes it on).

find_package(SDL2 CONFIG QUIET)
if(NOT TARGET SDL2::SDL2-static OR NOT TARGET SDL2::SDL2main)
    message(WARNING "SDL2 (static) not found, so telemetry_exporter_gui is not built. "
                    "Set SDL2_DIR to <vcpkg>/installed/x64-mingw-static/share/sdl2.")
    return()
endif()

FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG        v1.92.9b
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(imgui)  # no CMakeLists upstream: this only downloads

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
    log_buffer.cpp
    gui_app.cpp
    file_dialog.cpp
)

set_target_properties(telemetry_exporter_gui PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

target_link_libraries(telemetry_exporter_gui
    PRIVATE
    session
    config
    platform
    imgui
    SDL2::SDL2main
    comdlg32  # the Save As dialog
)

# Fully static, MinGW runtime included, so the exe starts from Explorer on a
# machine without MinGW on PATH.
target_link_options(telemetry_exporter_gui PRIVATE -static)
