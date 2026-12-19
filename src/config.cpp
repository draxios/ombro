// Ombro — persistent settings
// AGPL-3.0 License

#include "config.h"
#include "plugin.h"
#include <cwchar>

namespace ombro {

static const wchar_t* SECTION = L"Ombro";

std::wstring ResolveSettingsPath(HWND host, HINSTANCE dll) {
    std::wstring dir;

    // Ask the host for its settings directory (Winamp and most clones answer)
    if (host) {
        const wchar_t* iniDir = reinterpret_cast<const wchar_t*>(
            SendMessageW(host, WM_WA_IPC, 0, IPC_GETINIDIRECTORYW));
        if (iniDir) {
            size_t len = wcsnlen(iniDir, MAX_PATH);
            if (len > 0 && len < MAX_PATH) {
                dir.assign(iniDir, len);
                if (dir.back() != L'\\' && dir.back() != L'/') dir += L'\\';
                dir += L"Plugins";
                CreateDirectoryW(dir.c_str(), nullptr);   // fine if it exists
            }
        }
    }

    // Fallback: next to the DLL
    if (dir.empty()) {
        wchar_t buf[MAX_PATH] = {};
        DWORD n = GetModuleFileNameW(dll, buf, MAX_PATH);
        if (n > 0 && n < MAX_PATH) {
            dir.assign(buf, n);
            size_t slash = dir.find_last_of(L"\\/");
            dir = (slash != std::wstring::npos) ? dir.substr(0, slash) : std::wstring();
        }
    }

    if (dir.empty()) return std::wstring();
    return dir + L"\\vis_ombro.ini";
}

static int ReadInt(const std::wstring& path, const wchar_t* key, int def, int lo, int hi) {
    int v = (int)GetPrivateProfileIntW(SECTION, key, def, path.c_str());
    return (v < lo || v > hi) ? def : v;
}

static bool ReadBool(const std::wstring& path, const wchar_t* key, bool def) {
    return ReadInt(path, key, def ? 1 : 0, 0, 1) != 0;
}

static bool WriteInt(const std::wstring& path, const wchar_t* key, int value) {
    wchar_t buf[16];
    swprintf(buf, 16, L"%d", value);
    return WritePrivateProfileStringW(SECTION, key, buf, path.c_str()) != FALSE;
}

void LoadSettings(const std::wstring& path, Settings& s) {
    if (path.empty()) return;
    Settings d; // defaults

    s.autoCycle       = ReadBool(path, L"AutoCycle",       d.autoCycle);
    s.cycleSeconds    = ReadInt (path, L"CycleSeconds",    d.cycleSeconds, 3, 600);
    s.shuffle         = ReadBool(path, L"Shuffle",         d.shuffle);
    s.resumeLast      = ReadBool(path, L"ResumeLast",      d.resumeLast);
    s.showPresetNames = ReadBool(path, L"ShowPresetNames", d.showPresetNames);
    s.startFullscreen = ReadBool(path, L"StartFullscreen", d.startFullscreen);

    s.lastPreset      = ReadInt (path, L"LastPreset",      0, 0, 9999);

    // Window rect: only trust it if all four values are present and sane
    const int kMissing = -100000;
    int l = ReadInt(path, L"WindowLeft",   kMissing, -32000, 32000);
    int t = ReadInt(path, L"WindowTop",    kMissing, -32000, 32000);
    int r = ReadInt(path, L"WindowRight",  kMissing, -32000, 32000);
    int b = ReadInt(path, L"WindowBottom", kMissing, -32000, 32000);
    if (l != kMissing && t != kMissing && r != kMissing && b != kMissing
        && r - l >= 160 && b - t >= 120) {
        s.windowRect = {l, t, r, b};
        s.hasWindowRect = true;
    }
}

bool SaveOptions(const std::wstring& path, const Settings& s) {
    if (path.empty()) return false;
    bool ok = true;
    ok &= WriteInt(path, L"AutoCycle",       s.autoCycle ? 1 : 0);
    ok &= WriteInt(path, L"CycleSeconds",    s.cycleSeconds);
    ok &= WriteInt(path, L"Shuffle",         s.shuffle ? 1 : 0);
    ok &= WriteInt(path, L"ResumeLast",      s.resumeLast ? 1 : 0);
    ok &= WriteInt(path, L"ShowPresetNames", s.showPresetNames ? 1 : 0);
    ok &= WriteInt(path, L"StartFullscreen", s.startFullscreen ? 1 : 0);
    return ok;
}

bool SaveState(const std::wstring& path, const Settings& s) {
    if (path.empty()) return false;
    bool ok = true;
    ok &= WriteInt(path, L"LastPreset", s.lastPreset);
    if (s.hasWindowRect) {
        ok &= WriteInt(path, L"WindowLeft",   s.windowRect.left);
        ok &= WriteInt(path, L"WindowTop",    s.windowRect.top);
        ok &= WriteInt(path, L"WindowRight",  s.windowRect.right);
        ok &= WriteInt(path, L"WindowBottom", s.windowRect.bottom);
    }
    return ok;
}

} // namespace ombro
