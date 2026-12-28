/**
 * @file main_gui.cpp
 * @brief telemetry_exporter_gui: the window, the frame loop, SDL and Dear ImGui
 *        set-up (#56). What is drawn lives in GuiApp.
 */

#include <SDL.h>
#include <windows.h>

#include <cstdlib>
#include <string>
#include <vector>

#include "gui_app.h"
#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_sdlrenderer2.h"

#if !SDL_VERSION_ATLEAST(2, 0, 17)
#error imgui_impl_sdlrenderer2 needs SDL 2.0.17+ (SDL_RenderGeometry)
#endif

namespace {

constexpr const char* kWindowTitle = "SimRacing Dash Exporter";
constexpr wchar_t kWindowTitleW[] = L"SimRacing Dash Exporter";

/* One GUI at a time: two would fight over the COM port and the settings file. */
constexpr wchar_t kInstanceMutex[] = L"Local\\SimRacingDashExporterGui";

/* Frame pacing. Focused: vsync. In the background, where it sits while
 * racing, and minimised it only needs to keep the status current. The
 * telemetry is paced by SessionRunner's thread either way. */
constexpr int kUnfocusedWaitMs = 100;
constexpr int kMinimizedWaitMs = 250;

constexpr float kFontSize = 16.0f;  // before DPI scaling

/* No console to print to, so start-up failures get a message box. */
int Fail(const char* what) {
    const std::string text = std::string(what) + "\n\n" + SDL_GetError();
    MessageBoxA(nullptr, text.c_str(), kWindowTitle, MB_ICONERROR | MB_OK);
    return 1;
}

/* A saved position is only used if a good part of the window lands on a
 * display that is still there (monitors get unplugged). */
bool IsOnSomeDisplay(const WindowPlacement& window) {
    const SDL_Rect rect{window.x, window.y, window.width, window.height};
    for (int i = 0; i < SDL_GetNumVideoDisplays(); i++) {
        SDL_Rect bounds;
        SDL_Rect overlap;
        if (SDL_GetDisplayBounds(i, &bounds) == 0 && SDL_IntersectRect(&rect, &bounds, &overlap) &&
            overlap.w >= 100 && overlap.h >= 50) {
            return true;
        }
    }
    return false;
}

/* Segoe UI for the window and Consolas for the log, when Windows has them;
 * otherwise ImGui's built-in font. */
ImFont* LoadFonts() {
    ImGuiIO& io = ImGui::GetIO();
    ImFontConfig config;
    config.Flags |= ImFontFlags_NoLoadError;  // a missing file is not fatal

    const char* windir = std::getenv("WINDIR");
    const std::string fonts = std::string(windir ? windir : "C:\\Windows") + "\\Fonts\\";
    if (!io.Fonts->AddFontFromFileTTF((fonts + "segoeui.ttf").c_str(), 0.0f, &config)) {
        io.Fonts->AddFontDefault();
    }
    return io.Fonts->AddFontFromFileTTF((fonts + "consola.ttf").c_str(), 0.0f, &config);
}

}  // namespace

int main(int argc, char** argv) {
    HANDLE instance = CreateMutexW(nullptr, TRUE, kInstanceMutex);
    if (instance && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND other = FindWindowW(nullptr, kWindowTitleW)) {
            ShowWindow(other, SW_RESTORE);
            SetForegroundWindow(other);
        }
        return 0;
    }

    SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
    // Alt-tabbing in from the sim and clicking a button should press it, not just focus the window.
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        return Fail("Could not start SDL.");
    }

    GuiApp app(std::vector<std::string>(argv + 1, argv + argc));  // SDL2main hands over UTF-8

    const float scale = ImGui_ImplSDL2_GetContentScaleForDisplay(0);
    WindowPlacement placement = app.SavedWindow();
    int x = SDL_WINDOWPOS_CENTERED, y = SDL_WINDOWPOS_CENTERED;
    if (placement.has_position && IsOnSomeDisplay(placement)) {
        x = placement.x;
        y = placement.y;
    } else if (!placement.has_position) {
        // First run: the default size is in unscaled pixels.
        placement.width = static_cast<int>(placement.width * scale);
        placement.height = static_cast<int>(placement.height * scale);
    }
    const auto flags = static_cast<SDL_WindowFlags>(SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    SDL_Window* window = SDL_CreateWindow(kWindowTitle, x, y, placement.width, placement.height, flags);
    if (!window) {
        return Fail("Could not create the window.");
    }
    SDL_SetWindowMinimumSize(window, kMinWindowWidth, kMinWindowHeight);
    SDL_Renderer* renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_PRESENTVSYNC | SDL_RENDERER_ACCELERATED);
    if (!renderer) {
        return Fail("Could not create a renderer.");
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;  // the window placement lives in the exporter's own settings file
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.ScaleAllSizes(scale);
    style.FontScaleDpi = scale;
    style.FontSizeBase = kFontSize;

    ImGui_ImplSDL2_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer2_Init(renderer);
    app.SetLogFont(LoadFonts());

    /* The placement saved at exit is the last normal one: a maximised or
     * minimised window's own position is not one to restore. */
    WindowPlacement last_normal;
    last_normal.has_position = true;
    SDL_GetWindowPosition(window, &last_normal.x, &last_normal.y);
    SDL_GetWindowSize(window, &last_normal.width, &last_normal.height);

    bool done = false;
    while (!done) {
        const Uint32 window_flags = SDL_GetWindowFlags(window);
        const bool minimized = (window_flags & SDL_WINDOW_MINIMIZED) != 0;
        const bool focused = (window_flags & SDL_WINDOW_INPUT_FOCUS) != 0;
        const int wait_ms = minimized ? kMinimizedWaitMs : (focused ? 0 : kUnfocusedWaitMs);

        SDL_Event event;
        bool have_event = wait_ms > 0 ? SDL_WaitEventTimeout(&event, wait_ms) != 0 : SDL_PollEvent(&event) != 0;
        while (have_event) {
            ImGui_ImplSDL2_ProcessEvent(&event);
            if (event.type == SDL_QUIT) {
                done = true;
            } else if (event.type == SDL_WINDOWEVENT &&
                       (event.window.event == SDL_WINDOWEVENT_MOVED ||
                        event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) &&
                       !(SDL_GetWindowFlags(window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_MAXIMIZED))) {
                SDL_GetWindowPosition(window, &last_normal.x, &last_normal.y);
                SDL_GetWindowSize(window, &last_normal.width, &last_normal.height);
            }
            have_event = SDL_PollEvent(&event) != 0;
        }
        if (minimized) {
            continue;
        }

        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();
        app.Draw();
        ImGui::Render();

        SDL_RenderSetScale(renderer, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
    }

    app.Shutdown(last_normal);

    ImGui_ImplSDLRenderer2_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    if (instance) CloseHandle(instance);
    return 0;
}
