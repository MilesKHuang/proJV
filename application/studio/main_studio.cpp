// proJV studio -- window, GL context, ImGui init, main loop (design 08.5, D1).
//
// Platform backends, exactly as D1 decided:
//   Windows : imgui_impl_win32  (the only backend with a complete IME pipeline)
//             + a WGL OpenGL 3.3 core context, created by hand
//   Linux   : imgui_impl_sdl2   (GLFW has no IME support at all, which is a hard
//             defect, not a configuration problem) + an SDL GL context
//   Both    : imgui_impl_opengl3 for rendering, so there is ONE render path.
//
// Docking is ON and multi-viewport is ON for a real window: the Squad window runs in
// its own OS window (design 05, P2-1). A --screenshot run turns viewports off so the
// frame is read back from one back buffer. The layout is the TUI's fixed one for now;
// the dockspace host arrives with the blueprint editor (08.7).
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "imgui.h"

#include "studio/png_writer.h"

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

namespace {

// The TUI's own meta commands (--help / --version) are answered by the same
// parser, so `projv-studio --version` prints the same version string.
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

// `--dump-view-model [file]`: initialise, take one frame's snapshot, write it,
// exit. The TUI's event stream is the other half of the oracle; this is the
// window half (see docs/en/dev-guide/studio-gui.md).
bool dumpWanted(int argc, char** argv, std::string* outPath) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--dump-view-model") == 0) {
            if (i + 1 < argc && argv[i + 1][0] != '-') *outPath = argv[i + 1];
            return true;
        }
    }
    return false;
}

// `--screenshot out.png [--frames N] [--demo-chat]`: render N frames through the
// real draw path, read the back buffer back and write a PNG, then exit. The
// acceptance half of --dump-view-model: that one says what the derivation
// produced, this one says what a reader actually sees.
struct ShotArgs {
    std::string path;
    int frames = 4;
    bool demo = false;
    std::string expandKey;      // open ONE folded row, to prove the open state renders
    int scrollUp = 0;           // rows to scroll back before the frame is captured
    int streamEvery = 0;        // append a demo bubble every N frames (follow behaviour)
    bool agents = false;        // fabricate role cards: the band only exists during a squad
    int agentCount = 4;         // more than eight exercises the "...+K" fold
    bool todo = false;          // a TODO list with all four marks, to see the status icons
    bool task = false;          // two background tasks, to see the dock's task rows
    bool sleep = false;         // sleeping cards: identity + "Sleeping zzZ", no runtime at all
    std::string tab;            // --tab files: which left-column page the acceptance image shows
    int wish = -1;              // --demo-wish N: a fixed wish card (0 start, 1..3 stop, 4 cancel)
    std::string squad;          // --demo-squad NAME: the Squad window open on one definition
    bool squadLive = false;     // --demo-squad-live: the Run view without a run (working/idle shot)
    bool composer = false;      // a chip and text in the composer: the strip and the field
    bool insert = false;        // the insert selector, open, for a layout shot
    bool attachments = false;   // --demo-attachments [preview]: image + file capsules
    bool preview = false;       //   (the second word opens the image preview modal)
    std::string voice;          // --demo-voice recording|transcribing: the voice overlay
    bool palette = false;       // the visual system panel: theme cards over the editor
    bool paletteEditor = false; // the same panel, on its colour-editing layer
    bool frameStats = false;    // --frame-stats: write ms/frame beside the screenshot, and nowhere else
};

ShotArgs shotWanted(int argc, char** argv) {
    ShotArgs a;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--screenshot") == 0) {
            if (i + 1 < argc) a.path = argv[i + 1];
        } else if (std::strcmp(argv[i], "--frames") == 0) {
            if (i + 1 < argc) {
                const int n = std::atoi(argv[i + 1]);
                if (n > 0 && n <= 600) a.frames = n;
            }
        } else if (std::strcmp(argv[i], "--demo-chat") == 0) {
            a.demo = true;
        } else if (std::strcmp(argv[i], "--frame-stats") == 0) {
            a.frameStats = true;
        } else if (std::strcmp(argv[i], "--expand") == 0) {
            if (i + 1 < argc) a.expandKey = argv[i + 1];
        } else if (std::strcmp(argv[i], "--scroll-up") == 0) {
            if (i + 1 < argc) a.scrollUp = std::atoi(argv[i + 1]);
        } else if (std::strcmp(argv[i], "--demo-stream") == 0) {
            if (i + 1 < argc) a.streamEvery = std::atoi(argv[i + 1]);
        } else if (std::strcmp(argv[i], "--demo-agents") == 0) {
            a.agents = true;
            // An optional count, so the fold can be photographed: --demo-agents 12.
            if (i + 1 < argc && argv[i + 1][0] != '-') a.agentCount = std::atoi(argv[i + 1]);
        } else if (std::strcmp(argv[i], "--demo-todo") == 0) {
            a.todo = true;
        } else if (std::strcmp(argv[i], "--demo-task") == 0) {
            a.task = true;
        } else if (std::strcmp(argv[i], "--demo-sleep") == 0) {
            a.sleep = true;
        } else if (std::strcmp(argv[i], "--demo-wish") == 0) {
            a.wish = 0;
            if (i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9')
                a.wish = std::atoi(argv[i + 1]);
        } else if (std::strcmp(argv[i], "--demo-squad") == 0) {
            a.squad = "bigbang";
            if (i + 1 < argc && argv[i + 1][0] != '-') a.squad = argv[i + 1];
        } else if (std::strcmp(argv[i], "--tab") == 0) {
            if (i + 1 < argc) a.tab = argv[i + 1];
        } else if (std::strcmp(argv[i], "--demo-squad-live") == 0) {
            a.squadLive = true;
        } else if (std::strcmp(argv[i], "--demo-composer") == 0) {
            a.composer = true;
        } else if (std::strcmp(argv[i], "--demo-insert") == 0) {
            a.insert = true;
        } else if (std::strcmp(argv[i], "--demo-attachments") == 0) {
            a.attachments = true;
            // `--demo-attachments preview` also opens the image preview modal.
            if (i + 1 < argc && std::strcmp(argv[i + 1], "preview") == 0) a.preview = true;
        } else if (std::strcmp(argv[i], "--demo-voice") == 0) {
            a.voice = "recording";
            if (i + 1 < argc && argv[i + 1][0] != '-') a.voice = argv[i + 1];
        } else if (std::strcmp(argv[i], "--demo-palette") == 0) {
            a.palette = true;
        } else if (std::strcmp(argv[i], "--demo-palette-editor") == 0) {
            a.paletteEditor = true;
        }
    }
    return a;
}

} // namespace

// Paths dropped on the main window (WM_DROPFILES), handed to the app on the next
// frame. The platform layer carries the paths only -- classification is the app's.
#ifdef _WIN32
static std::vector<std::string> g_droppedPaths;
#endif

#ifdef _WIN32
// ---------------------------------------------------------------------------
// Windows: a hand-written WGL context. ImGui's examples use GLFW for this, but
// GLFW is exactly what D1 rejects (no IME), so the 60 lines it would hide are
// written out here instead.
// ---------------------------------------------------------------------------
#include <windows.h>
#include <shellapi.h>

#include <GL/gl.h>
#include <imm.h>

#include "imgui_impl_opengl3.h"
#include "imgui_impl_win32.h"
#include "platform/app/paths.h"

// opengl32's ABI is GL 1.1; a 3.3 context needs the ARB entry points.
typedef HGLRC(WINAPI* PFN_wglCreateContextAttribsARB)(HDC, HGLRC, const int*);
typedef BOOL(WINAPI* PFN_wglSwapIntervalEXT)(int);

// imgui_impl_win32.h keeps this declaration inside a '#if 0' block on purpose
// (it refuses to drag <windows.h> into its own header), so the app copies it.
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam,
                                                             LPARAM lParam);
namespace {
HGLRC g_hglrc = nullptr;
HDC g_hdc = nullptr;
HWND g_hwnd = nullptr;
int g_width = 1280;
int g_height = 800;

// The IME composition and candidate windows follow the caret. imgui_impl_win32
// 1.93 does NOT install a Platform_SetImeDataFn, so without this the candidate
// window sits in a corner on a Chinese input method (test A1 in the design).
void setImeData(ImGuiContext*, ImGuiViewport*, ImGuiPlatformImeData* data) {
    if (!g_hwnd || !data) return;
    HIMC himc = ImmGetContext(g_hwnd);
    if (!himc) return;
    if (data->WantVisible) {
        COMPOSITIONFORM cf = {};
        cf.dwStyle = CFS_POINT;
        cf.ptCurrentPos.x = static_cast<LONG>(data->InputPos.x);
        cf.ptCurrentPos.y = static_cast<LONG>(data->InputPos.y);
        ImmSetCompositionWindow(himc, &cf);
        CANDIDATEFORM cand = {};
        cand.dwIndex = 0;
        cand.dwStyle = CFS_CANDIDATEPOS;
        cand.ptCurrentPos = cf.ptCurrentPos;
        ImmSetCandidateWindow(himc, &cand);
    }
    ImmReleaseContext(g_hwnd, himc);
}

// ---- multi-viewport hooks (Win32 + OpenGL) ---------------------------------
// Win32+OpenGL is the one backend pair imgui cannot finish by itself: the Win32
// backend creates the second window and the OpenGL3 one draws into whatever context
// is current, but the pixel format on the new window's DC, the wglMakeCurrent switch
// and its SwapBuffers are the app's job (imgui example_win32_opengl3: "Win32+GL
// needs specific hooks for viewport"). Without them the Squad window is created,
// nothing is drawn into it (black), and the main window stops answering because
// RenderPlatformWindowsDefault clears and paints the secondary viewport into the
// MAIN back buffer.
struct ViewportWgl {
    HDC hdc = nullptr;
};

void viewportCreateWindow(ImGuiViewport* viewport) {
    HWND hwnd = static_cast<HWND>(viewport->PlatformHandle);
    ViewportWgl* data = new ViewportWgl();
    data->hdc = GetDC(hwnd);
    PIXELFORMATDESCRIPTOR pfd = {};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.cStencilBits = 8;
    const int pf = ChoosePixelFormat(data->hdc, &pfd);
    if (pf) SetPixelFormat(data->hdc, pf, &pfd);
    viewport->RendererUserData = data;
}

void viewportDestroyWindow(ImGuiViewport* viewport) {
    ViewportWgl* data = static_cast<ViewportWgl*>(viewport->RendererUserData);
    if (!data) return;
    if (data->hdc && viewport->PlatformHandle)
        ReleaseDC(static_cast<HWND>(viewport->PlatformHandle), data->hdc);
    delete data;
    viewport->RendererUserData = nullptr;
}

void viewportRenderWindow(ImGuiViewport* viewport, void*) {
    ViewportWgl* data = static_cast<ViewportWgl*>(viewport->RendererUserData);
    if (data && data->hdc && g_hglrc) wglMakeCurrent(data->hdc, g_hglrc);
}

void viewportSwapBuffers(ImGuiViewport* viewport, void*) {
    ViewportWgl* data = static_cast<ViewportWgl*>(viewport->RendererUserData);
    if (data && data->hdc) ::SwapBuffers(data->hdc);
}

LRESULT WINAPI wndProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    const LRESULT handled = ImGui_ImplWin32_WndProcHandler(hwnd, msg, w, l);
    // Probe the raw message path: without this I could not tell "the key map is
    // wrong" from "the key never arrived" (it was the latter).
    static FILE* wndlog = nullptr;
    static bool wndlogInit = false;
    if (!wndlogInit && std::getenv("PROJV_STUDIO_DEBUG_LAYOUT")) {
        wndlogInit = true;
        wndlog = std::fopen("wnd.log", "w");
    }
    if (wndlog && (msg == WM_KEYDOWN || msg == WM_CHAR || msg == WM_SYSKEYDOWN ||
                   msg == WM_SETFOCUS || msg == WM_KILLFOCUS || msg == WM_ACTIVATE)) {
        std::fprintf(wndlog, "msg=%u wparam=%llu handled=%lld\n", msg,
                     static_cast<unsigned long long>(w), static_cast<long long>(handled));
        std::fflush(wndlog);
    }
    if (handled) return true;
    switch (msg) {
    case WM_DROPFILES: {
        HDROP drop = reinterpret_cast<HDROP>(w);
        const UINT count = DragQueryFileW(drop, 0xFFFFFFFFu, nullptr, 0);
        for (UINT i = 0; i < count; ++i) {
            const UINT len = DragQueryFileW(drop, i, nullptr, 0);
            if (len == 0) continue;
            std::wstring wpath(len + 1, L'\0');
            DragQueryFileW(drop, i, &wpath[0], len + 1);
            const int bytes = WideCharToMultiByte(CP_UTF8, 0, wpath.c_str(), -1, nullptr, 0,
                                                  nullptr, nullptr);
            if (bytes <= 1) continue;
            std::string utf8(static_cast<size_t>(bytes - 1), '\0');
            WideCharToMultiByte(CP_UTF8, 0, wpath.c_str(), -1, &utf8[0], bytes, nullptr, nullptr);
            g_droppedPaths.push_back(std::move(utf8));
        }
        DragFinish(drop);
        return 0;
    }
    case WM_SIZE:
        if (w != SIZE_MINIMIZED) {
            g_width = LOWORD(l);
            g_height = HIWORD(l);
        }
        return 0;
    case WM_SYSCOMMAND:
        if ((w & 0xfff0) == SC_KEYMENU) return 0; // no alt-menu
        break;
    case WM_CLOSE:
        // Closing the window quits, which is the rule 0.8.4 shipped: there is no
        // tray to bring it back, and an invisible process nobody can reach (or
        // stop) is worse than losing the panes.
        PostQuitMessage(0);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}

bool createWindow(const wchar_t* title) {
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"proJVStudio";
    RegisterClassExW(&wc);

    // Let Windows decide the geometry: create the window, then MAXIMIZE it. Every
    // hand-computed size I tried disagreed with what ImGui believed the client was
    // (the window ended up taller than the screen and the status bar was drawn off
    // the framebuffer). A maximized window makes the two agree by construction.
    g_hwnd = CreateWindowExW(0, wc.lpszClassName, title, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                             CW_USEDEFAULT, 1200, 800, nullptr, nullptr, wc.hInstance, nullptr);
    if (!g_hwnd) return false;
    // File drop onto the main window (design 06, section 6): the WndProc turns
    // WM_DROPFILES into UTF-8 paths, the frame loop hands them to addDroppedPaths.
    // Split windows (the Squad OS window) do not accept drops -- drag to the main one.
    DragAcceptFiles(g_hwnd, TRUE);
    // Dropping from a non-elevated Explorer into an elevated window is filtered by
    // UIPI unless those two messages are let through explicitly.
    ChangeWindowMessageFilterEx(g_hwnd, WM_DROPFILES, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(g_hwnd, 0x0049 /* WM_COPYGLOBALDATA */, MSGFLT_ALLOW, nullptr);

    g_hdc = GetDC(g_hwnd);

    // A dummy context first: wglCreateContextAttribsARB only exists once a
    // context is current, which is the classic WGL bootstrap.
    PIXELFORMATDESCRIPTOR pfd = {};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.cStencilBits = 8;
    const int pf = ChoosePixelFormat(g_hdc, &pfd);
    if (!pf || !SetPixelFormat(g_hdc, pf, &pfd)) return false;
    HGLRC dummy = wglCreateContext(g_hdc);
    if (!dummy) return false;
    wglMakeCurrent(g_hdc, dummy);

    auto createAttribs = reinterpret_cast<PFN_wglCreateContextAttribsARB>(
        wglGetProcAddress("wglCreateContextAttribsARB"));
    if (createAttribs) {
        const int attribs[] = {
            0x2091, 3,          // WGL_CONTEXT_MAJOR_VERSION_ARB
            0x2092, 3,          // WGL_CONTEXT_MINOR_VERSION_ARB
            0x9126, 0x00000001, // WGL_CONTEXT_PROFILE_MASK_ARB, CORE
            0,
        };
        g_hglrc = createAttribs(g_hdc, nullptr, attribs);
    }
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(dummy);
    if (!g_hglrc) g_hglrc = wglCreateContext(g_hdc); // last resort: legacy context
    if (!g_hglrc) return false;
    if (!wglMakeCurrent(g_hdc, g_hglrc)) return false;

    // No vsync: the frame loop below paces itself to a fixed 30 fps. A throttled
    // swap parks this thread until the next vblank, and on a surface the driver
    // cannot present it can park it far longer -- with nothing pumping messages in
    // the meantime, which is exactly what Windows calls "not responding".
    auto swapInterval =
        reinterpret_cast<PFN_wglSwapIntervalEXT>(wglGetProcAddress("wglSwapIntervalEXT"));
    if (swapInterval) swapInterval(0);

    ShowWindow(g_hwnd, SW_SHOWMAXIMIZED);
    UpdateWindow(g_hwnd);
    return true;
}

void destroyWindow() {
    if (g_hglrc) {
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(g_hglrc);
        g_hglrc = nullptr;
    }
    if (g_hdc && g_hwnd) ReleaseDC(g_hwnd, g_hdc);
    if (g_hwnd) DestroyWindow(g_hwnd);
    g_hwnd = nullptr;
    g_hdc = nullptr;
}

// Map an ImGui key to the app's own key set. Everything else (text, Enter, mouse)
// belongs to the widget, exactly like the TUI's input component.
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
    // Arrows are NOT gated on WantTextInput: a single-line field has no vertical
    // caret movement, and the "/" menu plus the chat both need them while the
    // prompt line is focused. That gate is why the menu could never move.
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, false)) return studio::GKey::Up;
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, false)) return studio::GKey::Down;
    if (ImGui::IsKeyPressed(ImGuiKey_PageUp, false)) return studio::GKey::PageUp;
    if (ImGui::IsKeyPressed(ImGuiKey_PageDown, false)) return studio::GKey::PageDown;
    return studio::GKey::None;
}

} // namespace
#endif // _WIN32

#ifdef _WIN32
int runStudio(int argc, char** argv) {
    // A windowed binary has no console of its own. When it is started FROM a shell
    // (--version, --help, --dump-view-model), borrow the caller's so the output is
    // not swallowed.
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* f = nullptr;
        freopen_s(&f, "CONOUT$", "w", stdout);
        freopen_s(&f, "CONOUT$", "w", stderr);
    }
    if (const int meta = printMetaIfAsked(argc, argv); meta >= 0) return meta;
    std::string dumpPath;
    const bool dumpOnly = dumpWanted(argc, argv, &dumpPath);
    const ShotArgs shot = shotWanted(argc, argv);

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
    // A one-shot run: nobody is going to answer a scheduled task, and the process exits
    // before its turn could finish (see setDailyScheduleEnabled). The pane manifest is
    // off for the same reason: a user's real desk must not decide the bytes of an
    // acceptance artifact, and such a run must not overwrite that desk. `--demo-*`
    // without --screenshot is one too: it used to restore and overwrite the real desk.
    const bool oneShot = dumpOnly || !shot.path.empty() || shot.demo || shot.sleep ||
                         shot.agents || shot.todo || shot.task || shot.composer ||
                         shot.insert || shot.palette || shot.paletteEditor ||
                         shot.streamEvery > 0 || !shot.tab.empty() || shot.wish >= 0 ||
                         !shot.squad.empty() || shot.attachments || shot.preview ||
                         !shot.voice.empty();
    if (oneShot) {
        app.setDailyScheduleEnabled(false);
        app.setStatePersistenceEnabled(false);
    }
    if (!app.initialize()) {
        std::fputs("proJV studio: initialize() failed (see projv_files/logs)\n", stderr);
        return 1;
    }
    // --demo-sleep first: it puts sleeping cards in the slot table and returns the chat
    // area to the Daily view, so the demo transcript below has somewhere to land.
    if (shot.sleep) app.demoSleep();
    // A fixed transcript for a screenshot run: the fold has nothing to show on an
    // empty session, and an acceptance image must not depend on a live model.
    if (shot.demo) {
        app.loadDemoChat();
        // A demo run must show the chat, not the first-run key dialog.
        app.closeModal();
        // No "starting ..." receipt in an acceptance image; the dock stays, it is
        // part of the layout being looked at.
        app.setReceipt(std::string());
        if (!shot.expandKey.empty()) app.toggleRowCollapsed(shot.expandKey);
    }
    // The two bands design 03 adds: role cards above the transcript, and a composer
    // with a chip in it. Both need state a screenshot run does not have, so they get
    // the same treatment the fold got: a fixed demo state, set only from the CLI.
    if (shot.agents) app.demoAgents(shot.agentCount);
    if (shot.wish >= 0) app.demoWish(shot.wish);
    if (!shot.squad.empty()) app.openSquadDemo(shot.squad);
    if (shot.squadLive) app.demoSquadLive();
    if (shot.todo) app.demoTodo();
    if (shot.task) app.demoTask();
    // Which page of the left column the picture shows (the default is Sessions).
    if (shot.tab == "files") app.setLeftTab(studio::LeftTab::Files);
    else if (shot.tab == "sessions") app.setLeftTab(studio::LeftTab::Sessions);
    if (shot.insert) app.setDemoInsert(true);
    if (shot.attachments) app.demoAttachments(shot.preview);
    if (!shot.voice.empty()) app.demoVoice(shot.voice);
    if (shot.composer) {
        app.commitInput("look at the failing test in agent_loop.cpp");
        app.setPill("squad", "monica", "[monica]");
    }
    if (shot.palette) {
        app.openModal("theme");
        // A real pick, not a painted ring: the acceptance for the card grid is that
        // clicking one moves the ring AND switches the theme.
        app.palettePick(1);
        app.setPaletteEdit(false);
    }
    if (shot.paletteEditor) app.openModal("theme_editor");

    if (dumpOnly) {
        app.startSampling(); // BISECT: sampler on, no window
        app.tick();
        const std::string json = app.dumpJson();
        if (dumpPath.empty()) {
            std::fwrite(json.data(), 1, json.size(), stdout);
        } else if (FILE* f = std::fopen(dumpPath.c_str(), "wb")) {
            std::fwrite(json.data(), 1, json.size(), f);
            std::fclose(f);
            std::printf("view model -> %s (%zu bytes)\n", dumpPath.c_str(), json.size());
        } else {
            std::fprintf(stderr, "cannot write %s\n", dumpPath.c_str());
        }
    app.shutdown();
        return 0;
    }

    // Resource sampling: the window owns it, the headless paths never start it (a
    // --dump-view-model run must not spawn a sampler thread).
    app.startSampling();

    ImGui_ImplWin32_EnableDpiAwareness();
    if (!createWindow(L"proJV (studio)")) {
        std::fputs("proJV studio: cannot create the window / GL context\n", stderr);
    app.shutdown();
        return 1;
    }
    if (!shot.path.empty()) {
        // A fixed client size (a maximized window depends on the monitor) and no
        // window on screen while it renders.
        ShowWindow(g_hwnd, SW_HIDE);
        SetWindowPos(g_hwnd, nullptr, 0, 0, 1600, 1100, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable; // D1: docking on
    // The Squad window is a window of its own, not a panel painted over the chat:
    // multi-viewport on, and a floating ImGui window never auto-merges into the main
    // one -- it gets its own OS window (design 05, P2-1). A --screenshot run keeps
    // viewports off: the frame is read back from the one main back buffer.
    if (shot.path.empty()) {
        io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
        io.ConfigViewportsNoAutoMerge = true;
    }
    // NOT ConfigDpiScaleFonts: the studio scales its metrics itself (applyMetrics)
    // AND sets FontScaleDpi (studio_theme::loadFonts). Letting ImGui scale the atlas
    // as well multiplied the glyphs by the monitor scale twice -- at 150% every
    // character was drawn 2.25x while the layout was laid out for 1.5x, so text ran
    // past the right edge and was clipped, and Chinese (which has more ink) read a
    // size bigger than the Latin beside it. The monitor scale is honoured exactly
    // once now, through FontScaleDpi.
    io.ConfigDpiScaleFonts = false;
    io.IniFilename = nullptr; // no imgui.ini: the layout is fixed for now
    io.LogFilename = nullptr;
    ImGui::GetPlatformIO().Platform_SetImeDataFn = setImeData;

    const float dpi = ImGui_ImplWin32_GetDpiScaleForHwnd(g_hwnd);
    app.setDpiScale(dpi > 0.1f ? dpi : 1.0f);
    if (std::getenv("PROJV_STUDIO_DEBUG_LAYOUT")) {
        RECT cr = {0, 0, 0, 0};
        GetClientRect(g_hwnd, &cr);
        RECT wr = {0, 0, 0, 0};
        GetWindowRect(g_hwnd, &wr);
        MONITORINFO mi = {sizeof(MONITORINFO)};
        GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTOPRIMARY), &mi);
        std::fprintf(stderr,
                     "[studio] client=%ldx%ld window=%ldx%ld dpiScale=%.2f g=%dx%d "
                     "work=%ldx%ld@%ld,%ld\n",
                     cr.right - cr.left, cr.bottom - cr.top, wr.right - wr.left, wr.bottom - wr.top,
                     dpi, g_width, g_height, mi.rcWork.right - mi.rcWork.left,
                     mi.rcWork.bottom - mi.rcWork.top, mi.rcWork.left, mi.rcWork.top);
    }

    ImGui_ImplWin32_InitForOpenGL(g_hwnd);
    if (std::getenv("PROJV_STUDIO_DEBUG_LAYOUT")) {
        // A silently failed Init leaves BackendPlatformUserData null, and then EVERY key is
        // dropped by the WndProc handler while the window still paints. That bug is fixed;
        // the handshake report stays for the next one, behind the same switch as the trace.
        FILE* f = std::fopen("wnd.log", "a");
        if (f) {
            std::fprintf(f, "[init] hwnd=%p platform='%s' userdata=%p\n", (void*)g_hwnd,
                         ImGui::GetIO().BackendPlatformName ? ImGui::GetIO().BackendPlatformName
                                                            : "(null)",
                         ImGui::GetIO().BackendPlatformUserData);
            std::fclose(f);
        }
    }
    ImGui_ImplOpenGL3_Init("#version 130");
    if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
        // See viewportCreateWindow: Win32+GL needs these four hooks or a second
        // window comes up black and the main one stops taking input.
        ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
        pio.Renderer_CreateWindow = viewportCreateWindow;
        pio.Renderer_DestroyWindow = viewportDestroyWindow;
        pio.Platform_RenderWindow = viewportRenderWindow;
        pio.Renderer_SwapBuffers = viewportSwapBuffers;
    }

    studio_theme::applyStyle();
    // Metrics ONCE, scaled by the monitor DPI. ImGui does not scale its sizes with
    // the font, so without this a 150% display gets big glyphs in small padding --
    // every panel looked cramped for exactly that reason.
    studio_theme::applyMetrics(app.dpiScale());
    std::string fontErr;
    if (!studio_theme::loadFonts(app.dpiScale(), &fontErr))
        std::fprintf(stderr, "proJV studio: font: %s\n", fontErr.c_str());

    bool done = false;
    int frames = 0; // --screenshot only
    // Render cost, measured inside the loop. The loop sleeps to a 30 fps deadline, so a
    // stopwatch outside it times the deadline, not the work -- which is why the cap on
    // retained bubbles was never measured.
    double frameMsTotal = 0.0;
    int frameMsCount = 0;
    // The desktop notifier, and nothing else: this build has no notification-area
    // icon, so closing the window is the way out (see WM_CLOSE). Best effort -- a
    // platform that cannot notify leaves the turn-end cue to the beep.
    std::unique_ptr<ISystemNotifier> notifier(CreateSystemNotifier(g_hwnd));
    // A finished turn is announced from inside the frame, after the text of the turn
    // has been projected: the beep is the TUI's own cue, and the desktop
    // notification covers the case where the window is not what the reader watches.
    auto announceTurnEnd = [&app, &notifier]() {
        if (app.takeBeep()) tui::beepIdle();
        if (app.takeNotify() && notifier && notifier->available() &&
            GetForegroundWindow() != g_hwnd)
            notifier->notify("proJV", "a turn finished");
    };

    // One fixed cadence for the window: 30 frames a second, scheduled against a
    // deadline instead of "sleep a bit after whatever this frame cost". The deadline
    // absorbs Windows' ~15.6 ms timer granularity (a late frame is followed by a
    // shorter sleep, so the rate does not drift), and a frame that overruns resyncs
    // instead of bursting to catch up.
    constexpr long long kFrameBudgetMs = 1000 / 30;
    auto nextFrame = std::chrono::steady_clock::now();
    while (!done && !app.wantExit()) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) done = true;
        }
        if (done) break;

        const auto frameStart = std::chrono::steady_clock::now();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        // The app's key map runs BEFORE any widget is submitted, so Tab / Esc /
        // arrows / F-keys mean what they mean in the TUI even while the prompt
        // line has the keyboard.
        const studio::GKey key = translateKey();
        if (key != studio::GKey::None) app.handleKey(key);

#ifdef _WIN32
        if (!g_droppedPaths.empty()) {
            app.addDroppedPaths(g_droppedPaths);
            g_droppedPaths.clear();
        }
#endif
        app.tick();
        if (shot.streamEvery > 0 && (frames % shot.streamEvery) == 0) app.demoAppendOne();
        // The TUI's own cue, on the same edge it uses (a turn ending), and the
        // desktop notification when the window is not the place the reader is
        // looking: focused means the beep (and the transcript) already said it.
        announceTurnEnd();
        // One scroll request, once the layout has settled: an acceptance image of
        // an opened row has to show the row's own header, not the bottom of it.
        if (!shot.path.empty() && shot.scrollUp > 0 && frames == 3) app.scrollChat(shot.scrollUp);
        studio::drawFrame(app);

        ImGui::Render();
        const ThemeColors& T = ThemeManager::instance().current();
        const ImU32 bg = studio_theme::fromHex(T.windowBg);
        // The viewport must match what ImGui BELIEVES, not what WM_SIZE last said:
        // under DPI virtualisation those two disagree, and everything below the
        // smaller of them is drawn outside the framebuffer (the window looked
        // half-empty while the layout log showed a full 1920px of content).
        const ImVec2 fb = ImGui::GetIO().DisplaySize;
        const ImVec2 fbScale = ImGui::GetIO().DisplayFramebufferScale;
        glViewport(0, 0, static_cast<int>(fb.x * fbScale.x), static_cast<int>(fb.y * fbScale.y));
        glClearColor(((bg >> IM_COL32_R_SHIFT) & 0xFF) / 255.0f,
                     ((bg >> IM_COL32_G_SHIFT) & 0xFF) / 255.0f,
                     ((bg >> IM_COL32_B_SHIFT) & 0xFF) / 255.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        if (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
            // The Squad window (and anything else with its own viewport) is rendered
            // into its own OS window here; the call switches the current GL context.
            ImGui::UpdatePlatformWindows();
            ImGui::RenderPlatformWindowsDefault();
            wglMakeCurrent(g_hdc, g_hglrc);
        }
        if (!shot.path.empty()) {
            // The back buffer holds this frame until the swap, so read here, then
            // flip (OpenGL hands rows bottom-up) and write. No swap in shot mode:
            // a hidden window has nothing to present and vsync could block.
            if (++frames >= shot.frames) {
                const int w = static_cast<int>(fb.x * fbScale.x);
                const int h = static_cast<int>(fb.y * fbScale.y);
                std::vector<unsigned char> px(static_cast<size_t>(w) * static_cast<size_t>(h) * 3u);
                glFinish();
                glPixelStorei(GL_PACK_ALIGNMENT, 1);
                glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
                std::vector<unsigned char> flipped(px.size());
                const size_t stride = static_cast<size_t>(w) * 3u;
                for (int y = 0; y < h; ++y)
                    std::memcpy(flipped.data() + stride * static_cast<size_t>(y),
                                px.data() + stride * static_cast<size_t>(h - 1 - y), stride);
                const bool ok = studio::writePng(shot.path, w, h, flipped.data());
                std::printf("screenshot -> %s (%dx%d) %s\n", shot.path.c_str(), w, h,
                            ok ? "ok" : "WRITE FAILED");
                done = true;
                break;
            }
        } else {
            SwapBuffers(g_hdc);
        }

        ++frameMsCount;
        frameMsTotal += std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - frameStart)
                            .count();
        // The turn thread posts nothing, so the loop redraws on its own deadline and
        // picks up streamed text without an event to wait for.
        nextFrame += std::chrono::milliseconds(kFrameBudgetMs);
        const auto now = std::chrono::steady_clock::now();
        if (nextFrame > now)
            std::this_thread::sleep_for(nextFrame - now);
        else
            nextFrame = now; // behind: drop the missed slots, never draw a burst
    }

    // Only with --frame-stats: a WINDOWS-subsystem binary has no stdout to print to, so the
    // measurement is written beside the screenshot, same name, .frame.txt. A run that did not
    // ask for a measurement must not leave a file behind.
    if (shot.frameStats && frameMsCount > 0) {
        const std::string out = shot.path.empty() ? std::string("frame_cost.txt")
                                                  : (shot.path + ".frame.txt");
        if (FILE* f = std::fopen(out.c_str(), "wb")) {
            std::fprintf(f, "frames %d\nms_per_frame %.3f\n", frameMsCount,
                         frameMsTotal / frameMsCount);
            std::fclose(f);
        }
    }
    app.shutdown();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    destroyWindow();
    return 0;
}

// A GUI binary: /SUBSYSTEM:WINDOWS (see CMakeLists), so no console window opens
// behind the app. Arguments still come from the command line, and runStudio()
// borrows the caller's console when it has output to print.
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argc = 0;
    LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::string> storage;
    storage.reserve(static_cast<size_t>(argc > 0 ? argc : 1));
    for (int i = 0; i < argc; ++i) {
        const int n = WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, nullptr, 0, nullptr, nullptr);
        std::string s(n > 0 ? static_cast<size_t>(n - 1) : 0, '\0');
        if (n > 1) WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, s.data(), n, nullptr, nullptr);
        storage.push_back(std::move(s));
    }
    if (wide) LocalFree(wide);
    if (storage.empty()) storage.push_back("proJV_studio");
    std::vector<char*> argv;
    argv.reserve(storage.size());
    for (auto& s : storage)
        argv.push_back(s.data());
    return runStudio(static_cast<int>(argv.size()), argv.data());
}
#endif // _WIN32
