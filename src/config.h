#pragma once
// Ombro — persistent settings (INI file in the host's settings directory)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <string>

namespace ombro {

struct Settings {
    // Options (edited in the config dialog)
    bool autoCycle       = true;
    int  cycleSeconds    = 15;      // 3..600
    bool shuffle         = false;
    bool resumeLast      = true;    // start at the preset shown when last closed
    bool showPresetNames = true;    // on-screen preset name when it changes
    bool startFullscreen = false;

    // State (saved automatically when the visualization closes)
    int  lastPreset      = 0;
    bool hasWindowRect   = false;
    RECT windowRect      = {100, 100, 900, 700};
};

// Where settings live: <host ini dir>\Plugins\vis_ombro.ini, falling back to
// the folder holding the DLL when the host doesn't answer IPC_GETINIDIRECTORYW.
std::wstring ResolveSettingsPath(HWND host, HINSTANCE dll);

// Missing or malformed values keep their defaults; numbers are range-checked.
void LoadSettings(const std::wstring& path, Settings& s);

// Options and state are written separately so the config dialog (UI thread)
// and the visualization closing (vis thread) never overwrite each other's keys.
bool SaveOptions(const std::wstring& path, const Settings& s);
bool SaveState(const std::wstring& path, const Settings& s);

} // namespace ombro
