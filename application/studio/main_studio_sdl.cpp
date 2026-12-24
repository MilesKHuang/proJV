// proJV studio -- the Linux platform half (design 08.5, D1).
//
// SDL2 rather than GLFW, and that is a hard requirement, not a preference: GLFW
// has no IME support at all (no preedit, no candidate window positioning), so a
// Chinese user could not type into a GLFW window. SDL2 has had a stable ABI since
// 2013, which is also why the baseline Ubuntu 22.04 in docs/en/user-guide/01-install.md
// can use the distribution package (libsdl2-dev) instead of a vendored copy.
//
// Everything below mirrors studio/main_studio.cpp; the only differences are the
// window and event calls. Both call studio::App and studio::drawFrame, so the
// platform halves cannot drift apart in behaviour.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include "imgui.h"

#include "core/store/config.h"
#include "common/debug_log.h"
#include "platform/app/cli_args.h"
#include "platform/desktop/idesktop.h"
#include "platform/process/iprocess_runner.h"
#include "platform/process/isystem_util.h"
#include "platform/app/log_files.h"
#include "studio/studio_app.h"
#include "studio/studio_theme.h"
#include "tui/terminal.h"
#include "studio/studio_ui.h"
#include "view/theme_manager.h"

#include <SDL.h>
#include <SDL_opengl.h>

#include "imgui_impl_opengl3.h"
#include "imgui_impl_sdl2.h"
#include "platform/app/paths.h"

namespace {

int printMetaIfAsked(int argc, char** argv) {
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i)
        args.emplace_back(argv[i]);
    std::string text;
    if (const auto exitCode = cli_args::parseMetaArgs(args, text)) {
        std::fputs(text.c_str(), stdout);
        std::fflush(stdout);
        return *exitCode;
    }
    return -1;
}

bool dumpWanted(int argc, char** argv, std::string* outPath) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--dump-view-model") == 0) {
            if (i + 1 < argc && argv[i + 1][0] != '-') *outPath = argv[i + 1];
            return true;
        }
    }
    return false;
}

studio::GKey translateKey() {
    if (ImGui::IsKeyPressed(ImGuiKey_F1, false)) return studio::GKey::F1;
    if (ImGui::IsKeyPressed(ImGuiKey_F2, false)) return studio::GKey::F2;
    if (ImGui::IsKeyPressed(ImGuiKey_F3, false)) return studio::GKey::F3;
    if (ImGui::IsKeyPressed(ImGuiKey_F4, false)) return studio::GKey::F4;
    if (ImGui::IsKeyPressed(ImGuiKey_F5, false)) return studio::GKey::F5;
    if (ImGui::IsKeyPressed(ImGuiKey_F6, false)) return studio::GKey::F6;
    if (ImGui::IsKeyPressed(ImGuiKey_F7, false)) return studio::GKey::F7;
    if (ImGui::IsKeyPressed(ImGuiKey_F8, false)) return studio::GKey::F8;
    if (ImGui::IsKeyPressed(ImGuiKey_F9, false)) return studio::GKey::F9;
    if (ImGui::IsKeyPressed(ImGuiKey_F10, false)) return studio::GKey::F10;
    if (ImGui::IsKeyPressed(ImGuiKey_Tab, false)) return studio::GKey::Tab;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) return studio::GKey::Escape;
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, false) && !ImGui::GetIO().WantTextInput)
        return studio::GKey::Up;
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, false) && !ImGui::GetIO().WantTextInput)
        return studio::GKey::Down;
    if (ImGui::IsKeyPressed(ImGuiKey_PageUp, false) && !ImGui::GetIO().WantTextInput)
        return studio::GKey::PageUp;
    if (ImGui::IsKeyPressed(ImGuiKey_PageDown, false) && !ImGui::GetIO().WantTextInput)
        return studio::GKey::PageDown;
    return studio::GKey::None;
}

} // namespace

int main(int argc, char** argv) {
    if (const int meta = printMetaIfAsked(argc, argv); meta >= 0) return meta;
    std::string dumpPath;
    const bool dumpOnly = dumpWanted(argc, argv, &dumpPath);

    ISystemUtil* sys = CreateSystemUtil();
    SystemUtil::Init(sys);
    if (!dumpOnly) sys->InstallCrashHandler();

    loguru::g_stderr_verbosity = loguru::Verbosity_OFF;
    loguru::g_colorlogtostderr = false;
    {
        const std::string logDir = getProjvDir() + "/logs";
        std::error_code ec;
        std::filesystem::create_directories(logDir, ec);
        if (!ec) log_files::pruneOldLogs(logDir, 7);
        const std::string logPath = log_files::todayLogPath(logDir);
#ifdef PROJV_RELEASE
        loguru::add_file(logPath.c_str(), loguru::Append, loguru::Verbosity_WARNING);
#else
        loguru::add_file(logPath.c_str(), loguru::Append, loguru::Verbosity_MAX);
#endif
    }

    studio::App app;
    // A one-frame run must not read or overwrite the user's pane manifest.
    if (dumpOnly) app.setStatePersistenceEnabled(false);
    if (!app.initialize()) {
        std::fputs("proJV studio: initialize() failed (see projv_files/logs)\n", stderr);
        return 1;
    }

    if (dumpOnly) {
        app.tick();
        const std::string json = app.dumpJson();
        if (dumpPath.empty()) {
            std::fwrite(json.data(), 1, json.size(), stdout);
        } else if (FILE* f = std::fopen(dumpPath.c_str(), "wb")) {
            std::fwrite(json.data(), 1, json.size(), f);
            std::fclose(f);
            std::printf("view model -> %s (%zu bytes)\n", dumpPath.c_str(), json.size());
        }
        app.shutdown();
        return 0;
    }

    // Resource sampling: the window owns it, the headless paths never start it.
    app.startSampling();

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        std::fprintf(stderr, "proJV studio: SDL_Init: %s\n", SDL_GetError());
        app.shutdown();
        return 1;
    }

#if defined(__APPLE__)
    // macOS caps OpenGL at 3.2 Core and needs the forward-compatible flag; a
    // 3.2 core context accepts GLSL 150, not 130.
    const char* glslVersion = "#version 150";
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 2);
#else
    const char* glslVersion = "#version 130";
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
#endif
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);

    SDL_Window* window =
        SDL_CreateWindow("proJV (studio)", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1280,
                         800, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!window) {
        std::fprintf(stderr, "proJV studio: CreateWindow: %s\n", SDL_GetError());
        SDL_Quit();
        app.shutdown();
        return 1;
    }
    SDL_GLContext gl = SDL_GL_CreateContext(window);
    if (!gl) {
        std::fprintf(stderr, "proJV studio: GL context: %s\n", SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        app.shutdown();
        return 1;
    }
    SDL_GL_MakeCurrent(window, gl);
    // No vsync: the loop below paces itself to a fixed 30 fps (same rule as the
    // Win32 half). A throttled swap can park the thread on a surface the driver
    // cannot present, and nothing pumps messages while it does.
    SDL_GL_SetSwapInterval(0);

    // IME: SDL_TEXTEDITING carries the preedit and SDL_TEXTINPUT the committed
    // characters. Starting text input is what makes a Chinese input method work
    // at all in an SDL window (test A2 in the design doc).
    SDL_StartTextInput();

    float scale = 1.0f;
#if defined(__APPLE__)
    // macOS: the ImGui logical unit is the point, and the Retina backing scale
    // (2.0) arrives through io.DisplayFramebufferScale -- it only affects glyph
    // rasterization, not layout. The studio's tokens are 96-dpi css pixels, and on
    // macOS 1 css pixel == 1 point (browsers do the same), so the UI scale is 1.0.
    // SDL_GetDisplayDPI reports the panel's *physical* DPI here (~255 on this Mac),
    // which is not a UI scale; dividing it by 96 made everything ~2.7x too large,
    // and using the backing ratio (2.0) still made everything 2x too large.
    scale = 1.0f;
#else
    {
        const int display = SDL_GetWindowDisplayIndex(window);
        float ddpi = 0.0f, hdpi = 0.0f, vdpi = 0.0f;
        if (display >= 0 && SDL_GetDisplayDPI(display, &ddpi, &hdpi, &vdpi) == 0 && hdpi > 0.0f)
            scale = hdpi / 96.0f;
    }
#endif
    app.setDpiScale(scale);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    // The Squad window runs in its own OS window (design 05, P2-1): multi-viewport on,
    // floating windows never auto-merge into the main one (same as the Win32 half).
    io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
    io.ConfigViewportsNoAutoMerge = true;
    // Same rule as the Win32 front-end: the studio scales its own metrics
    // (applyMetrics) and sets FontScaleDpi (loadFonts), so ImGui must not scale the
    // atlas a second time. With both on, a 150% display drew every glyph at 2.25x
    // inside a layout built for 1.5x: text ran past its box and was clipped.
    io.ConfigDpiScaleFonts = false;
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;

    ImGui_ImplSDL2_InitForOpenGL(window, gl);
    ImGui_ImplOpenGL3_Init(glslVersion);

    studio_theme::applyStyle();
    studio_theme::applyMetrics(app.dpiScale());
    std::string fontErr;
    if (!studio_theme::loadFonts(app.dpiScale(), &fontErr))
        std::fprintf(stderr, "proJV studio: font: %s\n", fontErr.c_str());

    bool done = false;
    // The desktop notifier only. This build has no notification-area icon on either
    // platform, so closing the window quits (the rule 0.8.4 shipped); the toast still
    // covers the case where the window is not what the reader watches.
    std::unique_ptr<ISystemNotifier> notifier(CreateSystemNotifier(window));
    // One fixed cadence: 30 frames a second against a deadline, exactly as the Win32
    // half does it (see main_studio.cpp for why a deadline rather than a fixed
    // sleep). A frame that overruns resyncs instead of bursting.
    constexpr long long kFrameBudgetMs = 1000 / 30;
    auto nextFrame = std::chrono::steady_clock::now();
    while (!done && !app.wantExit()) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            ImGui_ImplSDL2_ProcessEvent(&e);
            if (e.type == SDL_QUIT) done = true;
            if (e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_CLOSE &&
                e.window.windowID == SDL_GetWindowID(window))
                done = true;
            // File drop (design 06, section 6): the paths go straight to the app --
            // the platform layer classifies nothing.
            if (e.type == SDL_DROPFILE && e.drop.file != nullptr) {
                std::vector<std::string> paths{std::string(e.drop.file)};
                app.addDroppedPaths(paths);
                SDL_free(e.drop.file);
            }
        }
        if (done) break;

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();

        const studio::GKey key = translateKey();
        if (key != studio::GKey::None) app.handleKey(key);

        app.tick();
        // Same cue as the Win32 half and the TUI (see main_studio.cpp).
        if (app.takeBeep()) tui::beepIdle();
        // A finished turn tells the desktop only when the window is not focused.
        if (app.takeNotify() && notifier && notifier->available() &&
            (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) == 0)
            notifier->notify("proJV", "a turn finished");
        studio::drawFrame(app);

        ImGui::Render();
        const ThemeColors& T = ThemeManager::instance().current();
        const ImU32 bg = studio_theme::fromHex(T.windowBg);
        int w = 0, h = 0;
        SDL_GL_GetDrawableSize(window, &w, &h);
        glViewport(0, 0, w, h);
        glClearColor(((bg >> IM_COL32_R_SHIFT) & 0xFF) / 255.0f,
                     ((bg >> IM_COL32_G_SHIFT) & 0xFF) / 255.0f,
                     ((bg >> IM_COL32_B_SHIFT) & 0xFF) / 255.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        if (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
            ImGui::UpdatePlatformWindows();
            ImGui::RenderPlatformWindowsDefault();
            SDL_GL_MakeCurrent(window, gl); // the call switches the current GL context
        }
        SDL_GL_SwapWindow(window);

        nextFrame += std::chrono::milliseconds(kFrameBudgetMs);
        const auto now = std::chrono::steady_clock::now();
        if (nextFrame > now)
            std::this_thread::sleep_for(nextFrame - now);
        else
            nextFrame = now; // behind: drop the missed slots, never draw a burst
    }

    app.shutdown();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    SDL_GL_DeleteContext(gl);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
