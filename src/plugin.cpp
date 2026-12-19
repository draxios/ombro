// Ombro — Winamp/Cabrio visualization plugin
// A WhiteCap-inspired wireframe math-soundscape visualizer
// AGPL-3.0 License
//
// Threading: Init, Render and Quit all run on the host's vis thread. The
// window is created on that thread, so its WndProc also runs there (messages
// are pumped from Render). Config runs on the UI thread and touches no shared
// state. No locking is needed as long as that holds.

#include "plugin.h"
#include "renderer.h"
#include "visualization.h"
#include "overlay.h"
#include "config.h"
#include "resource.h"
#include "version.h"
#include <atomic>
#include <cstdio>
#include <string>

// Sent to the vis window when the config dialog saved new options
#define WM_OMBRO_RELOAD_SETTINGS (WM_APP + 1)

// --- Globals ---
static winampVisModule g_module = {};
static winampVisHeader g_header = {};
static HWND g_visWindow = nullptr;
// Copy of g_visWindow readable from the UI thread (config dialog)
static std::atomic<HWND> g_visWindowShared{nullptr};

static ombro::Settings g_settings;
static std::wstring    g_settingsPath;
static ombro::Overlay  g_overlay;
static bool g_fullscreen = false;
static bool g_classRegistered = false;
static RECT g_windowedRect = {100, 100, 900, 700};
static LARGE_INTEGER g_perfFreq = {};
static LARGE_INTEGER g_lastTime = {};

static ombro::Renderer*      g_renderer = nullptr;
static ombro::Visualization* g_vis = nullptr;

static const wchar_t* VIS_CLASS_NAME = L"OmbroVisClass";
static const wchar_t* VIS_WINDOW_TITLE = L"Ombro";

// --- Forward declarations ---
static LRESULT CALLBACK VisWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
static void ToggleFullscreen(HWND hwnd);

// --- DPI awareness (loaded dynamically: APIs are Windows 10 1607+) ---
typedef void* OmbroDpiContext;  // DPI_AWARENESS_CONTEXT
typedef OmbroDpiContext (WINAPI *PFN_SetThreadDpiAwarenessContext)(OmbroDpiContext);
typedef UINT (WINAPI *PFN_GetDpiForWindow)(HWND);
static const OmbroDpiContext OMBRO_DPI_PER_MONITOR_V2 = (OmbroDpiContext)(intptr_t)-4;

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif

template<typename T>
static T GetUser32Proc(const char* name) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    return user32 ? reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(user32, name))) : nullptr;
}

// --- Window title shows the active preset ---
static void UpdateWindowTitle() {
    if (!g_visWindow || !g_vis) return;
    const char* name = g_vis->GetCurrentPresetName();
    wchar_t title[128];
    int n = swprintf(title, 128, L"%ls - ", VIS_WINDOW_TITLE);
    // Preset names are ASCII; widen without locale dependencies
    for (const char* c = name; c && *c && n < 127; ++c) title[n++] = (wchar_t)(unsigned char)*c;
    title[n < 128 ? n : 127] = 0;
    SetWindowTextW(g_visWindow, title);
}

// --- Keep the display awake while fullscreen (like a video player) ---
static void SetDisplayKeepAwake(bool on) {
    SetThreadExecutionState(on ? (ES_CONTINUOUS | ES_DISPLAY_REQUIRED) : ES_CONTINUOUS);
}

// --- Remember the windowed position for next session ---
// Fullscreen already saved it on entry; a minimized window reports a bogus rect.
static void CaptureWindowRect(HWND hwnd) {
    if (!g_fullscreen && !IsIconic(hwnd)) {
        RECT r;
        if (GetWindowRect(hwnd, &r)) g_windowedRect = r;
    }
    g_settings.windowRect = g_windowedRect;
    g_settings.hasWindowRect = true;
}

// --- On-screen preset name, e.g. "NEBULA   5/32" ---
static void ShowPresetNameOSD() {
    if (!g_vis) return;
    char text[96];
    snprintf(text, sizeof(text), "%s   %d/%d", g_vis->GetCurrentPresetName(),
             g_vis->GetPresetIndex() + 1, ombro::Visualization::GetPresetCount());
    g_overlay.ShowMessage(text, 2.5f);
}

// --- Push slideshow options into the engine ---
static void ApplyOptions() {
    if (!g_vis) return;
    g_vis->SetAutoCycle(g_settings.autoCycle);
    g_vis->SetCycleInterval((float)g_settings.cycleSeconds);
    g_vis->SetShuffle(g_settings.shuffle);
}

// --- Window procedure ---
static LRESULT CALLBACK VisWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_KEYDOWN:
        switch (wParam) {
        case VK_ESCAPE:
            if (g_fullscreen) {
                ToggleFullscreen(hwnd);
            } else {
                DestroyWindow(hwnd);
            }
            return 0;
        case VK_F11:
            ToggleFullscreen(hwnd);
            return 0;
        case VK_RIGHT:
            if (g_vis) g_vis->NextPreset();
            return 0;
        case VK_LEFT:
            if (g_vis) g_vis->PrevPreset();
            return 0;
        case VK_SPACE:
            if (g_vis) g_vis->RandomPreset();
            return 0;
        case VK_SCROLL:
            // Preset lock (same key MilkDrop uses). Session-only: the saved
            // auto-cycle option in the config dialog is unchanged.
            if (g_vis) {
                bool lock = g_vis->GetAutoCycle();
                g_vis->SetAutoCycle(!lock);
                g_overlay.ShowMessage(lock ? "PRESET LOCKED" : "PRESET UNLOCKED", 1.5f);
            }
            return 0;
        case VK_F1:
            g_overlay.ToggleHelp();
            return 0;
        case VK_F2:
            ShowPresetNameOSD();
            return 0;
        default:
            // Forward unhandled keys to host for media controls
            if (g_module.hwndParent)
                PostMessageW(g_module.hwndParent, msg, wParam, lParam);
            return 0;
        }

    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case ID_VIS_NEXT:   if (g_vis) g_vis->NextPreset();   return 0;
        case ID_VIS_PREV:   if (g_vis) g_vis->PrevPreset();   return 0;
        case ID_VIS_RANDOM: if (g_vis) g_vis->RandomPreset(); return 0;
        case ID_VIS_FS:     ToggleFullscreen(hwnd);            return 0;
        }
        break;

    case WM_LBUTTONDBLCLK:
        ToggleFullscreen(hwnd);
        return 0;

    case WM_SETCURSOR:
        // Hide the mouse cursor over the visualization while fullscreen
        if (g_fullscreen && LOWORD(lParam) == HTCLIENT) {
            SetCursor(nullptr);
            return TRUE;
        }
        break;

    case WM_SIZE:
        if (g_renderer && wParam != SIZE_MINIMIZED) {
            int w = LOWORD(lParam);
            int h = HIWORD(lParam);
            if (w > 0 && h > 0)
                g_renderer->Resize(w, h);
        }
        return 0;

    case WM_DPICHANGED:
        // Per-monitor DPI: move/resize to the rectangle Windows suggests
        if (!g_fullscreen && lParam) {
            const RECT* r = reinterpret_cast<const RECT*>(lParam);
            SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return 0;

    case WM_OMBRO_RELOAD_SETTINGS:
        // Config dialog saved new options (UI thread → vis thread hand-off)
        ombro::LoadSettings(g_settingsPath, g_settings);
        ApplyOptions();
        return 0;

    case WM_DESTROY:
        CaptureWindowRect(hwnd);
        g_visWindowShared = nullptr;
        if (g_fullscreen) {
            SetDisplayKeepAwake(false);
            g_fullscreen = false;
        }
        g_visWindow = nullptr;
        return 0;

    case WM_ERASEBKGND:
        return 1; // Prevent flicker
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static void ToggleFullscreen(HWND hwnd) {
    if (!g_fullscreen) {
        // Get monitor dimensions
        HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi = {};
        mi.cbSize = sizeof(mi);
        if (!GetMonitorInfoW(mon, &mi)) return;

        // Save windowed position
        GetWindowRect(hwnd, &g_windowedRect);

        SetWindowLongW(hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(hwnd, HWND_TOP,
                     mi.rcMonitor.left, mi.rcMonitor.top,
                     mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top,
                     SWP_FRAMECHANGED);
        g_fullscreen = true;
        SetDisplayKeepAwake(true);
    } else {
        SetWindowLongW(hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        SetWindowPos(hwnd, HWND_NOTOPMOST,
                     g_windowedRect.left, g_windowedRect.top,
                     g_windowedRect.right - g_windowedRect.left,
                     g_windowedRect.bottom - g_windowedRect.top,
                     SWP_FRAMECHANGED);
        g_fullscreen = false;
        SetDisplayKeepAwake(false);
    }
}

// --- Plugin callbacks ---
// Runs on the host's UI thread. Works on its own Settings copy and only talks
// to the vis thread by posting a message, so no shared state is touched.
static void UpdateConfigEnableState(HWND dlg) {
    BOOL cycle = IsDlgButtonChecked(dlg, IDC_AUTOCYCLE) == BST_CHECKED;
    EnableWindow(GetDlgItem(dlg, IDC_INTERVAL), cycle);
    EnableWindow(GetDlgItem(dlg, IDC_INTERVAL_LABEL), cycle);
    EnableWindow(GetDlgItem(dlg, IDC_INTERVAL_RANGE), cycle);
    EnableWindow(GetDlgItem(dlg, IDC_SHUFFLE), cycle);
}

static INT_PTR CALLBACK ConfigDlgProc(HWND dlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    ombro::Settings* s = reinterpret_cast<ombro::Settings*>(GetWindowLongPtrW(dlg, DWLP_USER));
    switch (msg) {
    case WM_INITDIALOG: {
        s = reinterpret_cast<ombro::Settings*>(lParam);
        SetWindowLongPtrW(dlg, DWLP_USER, (LONG_PTR)s);
        CheckDlgButton(dlg, IDC_AUTOCYCLE,  s->autoCycle       ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(dlg, IDC_SHUFFLE,    s->shuffle         ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(dlg, IDC_RESUME,     s->resumeLast      ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(dlg, IDC_SHOWNAMES,  s->showPresetNames ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(dlg, IDC_FULLSCREEN, s->startFullscreen ? BST_CHECKED : BST_UNCHECKED);
        SetDlgItemInt(dlg, IDC_INTERVAL, (UINT)s->cycleSeconds, FALSE);
        SendDlgItemMessageW(dlg, IDC_INTERVAL, EM_LIMITTEXT, 3, 0);
        UpdateConfigEnableState(dlg);
        wchar_t title[64];
        swprintf(title, 64, L"Ombro Settings (v%hs)", OMBRO_VERSION_STRING);
        SetWindowTextW(dlg, title);
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case IDC_AUTOCYCLE:
            UpdateConfigEnableState(dlg);
            return TRUE;
        case IDOK: {
            BOOL ok = FALSE;
            UINT secs = GetDlgItemInt(dlg, IDC_INTERVAL, &ok, FALSE);
            if (!ok || secs < 3 || secs > 600) {
                MessageBoxW(dlg, L"Seconds per preset must be between 3 and 600.",
                            L"Ombro Settings", MB_OK | MB_ICONWARNING);
                SetFocus(GetDlgItem(dlg, IDC_INTERVAL));
                SendDlgItemMessageW(dlg, IDC_INTERVAL, EM_SETSEL, 0, -1);
                return TRUE;
            }
            s->cycleSeconds    = (int)secs;
            s->autoCycle       = IsDlgButtonChecked(dlg, IDC_AUTOCYCLE)  == BST_CHECKED;
            s->shuffle         = IsDlgButtonChecked(dlg, IDC_SHUFFLE)    == BST_CHECKED;
            s->resumeLast      = IsDlgButtonChecked(dlg, IDC_RESUME)     == BST_CHECKED;
            s->showPresetNames = IsDlgButtonChecked(dlg, IDC_SHOWNAMES)  == BST_CHECKED;
            s->startFullscreen = IsDlgButtonChecked(dlg, IDC_FULLSCREEN) == BST_CHECKED;
            EndDialog(dlg, IDOK);
            return TRUE;
        }
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

static void __cdecl VisConfig(winampVisModule* mod) {
    std::wstring path = ombro::ResolveSettingsPath(mod->hwndParent, mod->hDllInstance);
    ombro::Settings s;
    ombro::LoadSettings(path, s);

    INT_PTR result = DialogBoxParamW(mod->hDllInstance, MAKEINTRESOURCEW(IDD_CONFIG),
                                     mod->hwndParent, ConfigDlgProc, (LPARAM)&s);
    if (result != IDOK) return;

    if (!ombro::SaveOptions(path, s)) {
        MessageBoxW(mod->hwndParent,
            L"Ombro could not save its settings file.\n\n"
            L"Check that the player's settings folder is writable.",
            L"Ombro Settings", MB_OK | MB_ICONWARNING);
        return;
    }

    // Apply live if the visualization is running
    HWND vis = g_visWindowShared.load();
    if (vis) PostMessageW(vis, WM_OMBRO_RELOAD_SETTINGS, 0, 0);
}

static void CleanupWindowClass(HINSTANCE inst) {
    if (g_classRegistered) {
        UnregisterClassW(VIS_CLASS_NAME, inst);
        g_classRegistered = false;
    }
}

static int __cdecl VisInit(winampVisModule* mod) {
    if (g_visWindow) return 0; // Already running

    mod->spectrumNch = 2;
    mod->waveformNch = 2;
    mod->delayMs = 16;   // ~60 fps
    mod->latencyMs = 0;

    // Load settings. The saved window rect is only used if it is still on a
    // connected monitor (a laptop undocked from its external display, etc.).
    g_settingsPath = ombro::ResolveSettingsPath(mod->hwndParent, mod->hDllInstance);
    g_settings = ombro::Settings();
    ombro::LoadSettings(g_settingsPath, g_settings);
    bool restoredRect = false;
    if (g_settings.hasWindowRect &&
        MonitorFromRect(&g_settings.windowRect, MONITOR_DEFAULTTONULL) != nullptr) {
        g_windowedRect = g_settings.windowRect;
        restoredRect = true;
    }

    // Register window class. A previous session that crashed before Quit can
    // leave it registered; reuse it rather than failing.
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = VisWndProc;
    wc.hInstance = mod->hDllInstance;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = VIS_CLASS_NAME;
    if (RegisterClassExW(&wc)) {
        g_classRegistered = true;
    } else if (GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return 1;
    }

    // Create the window per-monitor DPI aware so D3D renders at native
    // resolution instead of being bitmap-stretched (blurry) on high-DPI displays.
    // Thread DPI context is restored right after so the host is unaffected.
    auto setThreadDpi = GetUser32Proc<PFN_SetThreadDpiAwarenessContext>("SetThreadDpiAwarenessContext");
    OmbroDpiContext prevDpi = setThreadDpi ? setThreadDpi(OMBRO_DPI_PER_MONITOR_V2) : nullptr;

    int startW = g_windowedRect.right - g_windowedRect.left;
    int startH = g_windowedRect.bottom - g_windowedRect.top;
    g_visWindow = CreateWindowExW(
        0, VIS_CLASS_NAME, VIS_WINDOW_TITLE,
        WS_OVERLAPPEDWINDOW,
        g_windowedRect.left, g_windowedRect.top,
        startW, startH,
        nullptr, nullptr, mod->hDllInstance, nullptr);

    if (setThreadDpi && prevDpi) setThreadDpi(prevDpi);

    if (!g_visWindow) {
        CleanupWindowClass(mod->hDllInstance);
        return 1;
    }

    // Scale the default size for the monitor's DPI (no-op at 100%). A restored
    // rect is already in physical pixels, so it is used as-is.
    auto getDpiForWindow = GetUser32Proc<PFN_GetDpiForWindow>("GetDpiForWindow");
    UINT dpi = getDpiForWindow ? getDpiForWindow(g_visWindow) : 96;
    if (dpi > 96 && !restoredRect) {
        SetWindowPos(g_visWindow, nullptr, 0, 0,
                     MulDiv(startW, dpi, 96), MulDiv(startH, dpi, 96),
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    ShowWindow(g_visWindow, SW_SHOW);

    // Get client rect for renderer
    RECT rc;
    GetClientRect(g_visWindow, &rc);
    int clientW = rc.right - rc.left;
    int clientH = rc.bottom - rc.top;
    if (clientW <= 0) clientW = 1;
    if (clientH <= 0) clientH = 1;

    // Initialize renderer
    g_renderer = new ombro::Renderer();
    if (!g_renderer->Init(g_visWindow, clientW, clientH)) {
        delete g_renderer;
        g_renderer = nullptr;
        DestroyWindow(g_visWindow);
        g_visWindow = nullptr;
        CleanupWindowClass(mod->hDllInstance);
        MessageBoxW(mod->hwndParent,
            L"Ombro could not initialize Direct3D 11.\n\n"
            L"A GPU with Direct3D 10.1 or newer is required.",
            L"Ombro", MB_OK | MB_ICONERROR);
        return 1;
    }

    // Initialize visualization
    g_vis = new ombro::Visualization();
    g_vis->Init();
    ApplyOptions();
    if (g_settings.resumeLast)
        g_vis->SetPreset(g_settings.lastPreset % ombro::Visualization::GetPresetCount(), true);
    g_overlay = ombro::Overlay();

    // Register external vis window with host
    if (mod->hwndParent)
        SendMessageW(mod->hwndParent, WM_WA_IPC, (WPARAM)g_visWindow, IPC_SETVISWND);

    // Initialize timing
    QueryPerformanceFrequency(&g_perfFreq);
    if (g_perfFreq.QuadPart == 0) g_perfFreq.QuadPart = 1; // Guard against zero
    QueryPerformanceCounter(&g_lastTime);

    g_fullscreen = false;
    g_visWindowShared = g_visWindow;
    if (g_settings.startFullscreen)
        ToggleFullscreen(g_visWindow);
    return 0;
}

static int __cdecl VisRender(winampVisModule* mod) {
    if (!g_visWindow || !IsWindow(g_visWindow)) return 1;
    if (!g_renderer || !g_vis) return 1;

    // Compute delta time
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    float dt = (g_perfFreq.QuadPart > 0)
        ? (float)(now.QuadPart - g_lastTime.QuadPart) / (float)g_perfFreq.QuadPart
        : 0.016f;
    g_lastTime = now;
    // Clamp dt to avoid large jumps
    if (dt > 0.1f) dt = 0.1f;
    if (dt < 0.0f) dt = 0.0f;

    // Minimized: keep audio analysis and preset clock running, skip the GPU
    bool minimized = IsIconic(g_visWindow) != FALSE;

    // Handle device lost — attempt recovery (retried each frame until it works)
    if (!minimized && g_renderer->IsDeviceLost()) {
        g_renderer->HandleDeviceLost();
    }

    // Update visualization
    g_vis->Update(dt, mod->spectrumData, mod->waveformData);
    if (g_vis->ConsumePresetChanged()) {
        UpdateWindowTitle();
        if (g_settings.showPresetNames) ShowPresetNameOSD();
    }
    g_overlay.Update(dt);

    if (!minimized && !g_renderer->IsDeviceLost()) {
        // Compute view-projection matrix
        int w = g_renderer->GetWidth();
        int h = g_renderer->GetHeight();
        float aspect = (h > 0) ? (float)w / (float)h : 1.0f;
        float viewProj[16];
        g_vis->GetViewProjectionMatrix(viewProj, aspect);

        // Render
        g_renderer->BeginFrame(g_vis->GetFadeAmount());
        g_renderer->DrawLines(
            g_vis->GetVertices(), g_vis->GetVertexCount(),
            g_vis->GetIndices(), g_vis->GetIndexCount(),
            viewProj);
        g_renderer->Composite();

        // On-screen text goes on top of the composite, outside the trails
        if (g_overlay.Build(w, h)) {
            float screen[16];
            g_overlay.GetScreenMatrix(w, h, screen);
            g_renderer->DrawLines(
                g_overlay.GetVertices(), g_overlay.GetVertexCount(),
                g_overlay.GetIndices(), g_overlay.GetIndexCount(),
                screen);
        }
        g_renderer->Present();
    }

    // Process window messages
    MSG msg;
    while (PeekMessageW(&msg, g_visWindow, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    return 0;
}

static void __cdecl VisQuit(winampVisModule* mod) {
    // Unregister external vis window
    if (mod->hwndParent)
        SendMessageW(mod->hwndParent, WM_WA_IPC, 0, IPC_SETVISWND);

    // Remember where we were. If the user already closed the window, WM_DESTROY
    // captured its position; otherwise capture it now, before the swap chain
    // and window are torn down.
    if (g_visWindow) CaptureWindowRect(g_visWindow);
    if (g_vis) g_settings.lastPreset = g_vis->GetPresetIndex();
    ombro::SaveState(g_settingsPath, g_settings);

    if (g_renderer) {
        g_renderer->Shutdown();
        delete g_renderer;
        g_renderer = nullptr;
    }

    if (g_vis) {
        delete g_vis;
        g_vis = nullptr;
    }

    if (g_visWindow) {
        DestroyWindow(g_visWindow);
        g_visWindow = nullptr;
    }

    if (g_fullscreen) SetDisplayKeepAwake(false);
    CleanupWindowClass(mod->hDllInstance);
    g_fullscreen = false;
}

// --- Module enumeration ---
static winampVisModule* __cdecl GetModule(int index) {
    if (index != 0) return nullptr;

    g_module.description = (char*)"Ombro";
    g_module.Config = VisConfig;
    g_module.Init = VisInit;
    g_module.Render = VisRender;
    g_module.Quit = VisQuit;
    return &g_module;
}

// --- DLL exports ---
extern "C" {

__declspec(dllexport) winampVisHeader* __cdecl winampVisGetHeader(HWND hwndParent) {
    (void)hwndParent;
    g_header.version = VIS_HDRVER;
    g_header.description = (char*)OMBRO_DESCRIPTION;
    g_header.getModule = GetModule;
    return &g_header;
}

__declspec(dllexport) winampVisHeader* __cdecl cabrioVisGetHeader(HWND hwndParent) {
    return winampVisGetHeader(hwndParent);
}

__declspec(dllexport) int __cdecl winampUninstallPlugin(HINSTANCE hDllInst, HWND hwndDlg, int param) {
    (void)hDllInst; (void)hwndDlg; (void)param;
    return 0; // Can uninstall immediately
}

} // extern "C"

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
    }
    return TRUE;
}
