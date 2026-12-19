# CLAUDE.md — Ombro

## Project Overview

Ombro is a visualization plugin DLL for the Cabrio Desktop media player (Winamp-compatible). It renders real-time wireframe math-soundscapes driven by audio — a modern recreation of WhiteCap-style visualizations using Direct3D 11.

Licensed under **AGPL-3.0**.

## Repository Structure

```
ombro/
├── CLAUDE.md              # AI assistant guidelines (this file)
├── LICENSE                # AGPL-3.0 license
├── CMakeLists.txt         # Build configuration (generates VS 2022 solution)
├── ombro.def              # DLL export definitions (undecorated symbols)
├── .gitignore             # Build artifacts exclusions
├── .github/workflows/
│   └── build.yml          # CI: MSVC x64/Win32 + MinGW cross-compile, export check, engine tests
├── tests/
│   ├── CMakeLists.txt     # Standalone, platform-free test build (Linux/macOS/Windows)
│   └── engine_tests.cpp   # Engine + overlay tests (continuity, beats, slideshow, overlay)
└── src/
    ├── version.h          # Single source of truth for version number + host description
    ├── resource.h         # Resource IDs (settings dialog)
    ├── ombro.rc           # Windows resources: VERSIONINFO + settings dialog
    ├── plugin.h           # Winamp/Cabrio vis plugin interface (structs, IPC, commands)
    ├── plugin.cpp         # DLL entry point, exports, plugin lifecycle, window management
    ├── config.h/.cpp      # Persistent settings (INI via host's settings directory)
    ├── vertex.h           # Vertex struct (no Windows headers — keeps the engine portable)
    ├── overlay.h/.cpp     # On-screen display: vector stroke font, preset names, help panel
    ├── shaders.h          # Embedded HLSL shaders (wireframe + fullscreen fade)
    ├── renderer.h         # D3D11 renderer class declaration
    ├── renderer.cpp       # D3D11 renderer: device, swap chain, ping-pong afterglow, draw
    ├── visualization.h    # Visualization engine: presets, audio analysis, surface generation
    └── visualization.cpp  # Math surfaces, camera orbit, preset transitions, audio processing
```

## Architecture

### Plugin Interface (`plugin.h`, `plugin.cpp`)
- Exports `winampVisGetHeader` and `cabrioVisGetHeader` via C linkage
- One module: "Ombro" — Init/Render/Quit on the vis thread, Config on the UI thread
- Window procedure handles keyboard (Esc, F11, arrows, space), host commands (WM_COMMAND), and fullscreen toggle
- **Threading**: the window is created on the vis thread and messages are pumped from `Render`, so WndProc, Init, Render and Quit all share one thread — no locking. `Config` (UI thread) only shows a dialog
- Window is created per-monitor DPI aware (dynamically loaded, Win10 1607+) and handles `WM_DPICHANGED`
- Borderless fullscreen hides the cursor and keeps the display awake (`SetThreadExecutionState`)
- Rendering is skipped while minimized (audio analysis and preset clock keep running)
- Window title shows the active preset name; on-screen preset name (`NAME  n/32`) fades in/out on change when enabled
- **Settings** (`config.h/.cpp`): `<host ini dir>\Plugins\vis_ombro.ini` (from `IPC_GETINIDIRECTORYW`; falls back to the DLL's folder). *Options* (auto-cycle, seconds per preset, shuffle, resume last preset, show names, start fullscreen) are written only by the config dialog; *state* (last preset, window rect) only when the visualization closes — separate keys, so the two threads never clobber each other. A saved window rect is ignored if it's no longer on a connected monitor
- **Config dialog** (`IDD_CONFIG` in `ombro.rc`) runs on the UI thread on its own `Settings` copy; on OK it saves and posts `WM_OMBRO_RELOAD_SETTINGS` to the vis window, which reloads on the vis thread (`g_visWindowShared` is the only cross-thread variable, an `std::atomic<HWND>`)
- Host description string is plain ASCII (hosts display it in the ANSI code page)

### Renderer (`renderer.h`, `renderer.cpp`)
- Direct3D 11 with feature level 11.0 (fallback to 10.1); device creation falls back hardware → WARP, flip-model swap chain (`FLIP_DISCARD` → `FLIP_SEQUENTIAL`) → legacy `DISCARD` for Windows 7, and debug layer → no debug layer
- Every D3D call that can fail is checked. **Device lost** (removed/reset/hung, or render targets that can't be rebuilt after a resize) sets `IsDeviceLost()`; the plugin calls `HandleDeviceLost()` each frame until the whole pipeline is rebuilt. Draw calls are no-ops while not ready
- Frame sequence: `BeginFrame` → `DrawLines` (surface, into the afterglow target) → `Composite` (afterglow → back buffer) → `DrawLines` (overlay, straight onto the back buffer so text never smears into the trails) → `Present`
- DXGI's Alt+Enter exclusive-fullscreen is disabled (`DXGI_MWA_NO_ALT_ENTER`) — we use our own borderless fullscreen
- **Ping-pong afterglow**: two R16G16B16A16_FLOAT offscreen render targets for banding-free fade trails; each frame fades the previous frame and composites new wireframe, then copies to the swap chain back buffer
- **Additive blending** for wireframe lines — creates phosphor-glow at line intersections (WhiteCap signature)
- Shaders compiled at runtime from embedded HLSL strings via `D3DCompile`
- Dynamic vertex/index buffers that auto-grow
- Wireframe rasterizer state with antialiased lines

### Visualization (`visualization.h`, `visualization.cpp`)
- 80×80 grid mesh (6,400 vertices, 25,280 line indices)
- **Spectrum-mapped displacement** (WhiteCap signature): each grid row corresponds to a frequency bin, so spectrum energy directly drives Z height — you can *see* the music as terrain
- **Waveform overlay**: raw audio waveform shape embedded into the surface along the X axis
- **Grid XY warping**: sinusoidal distortion of grid positions creates organic, flowing motion instead of rigid lines
- **Flow field displacement**: directional streaming motion with configurable angle and speed — vertices displace perpendicular to flow direction for a streaming fabric effect
- **Radial topology blending**: `radialMix` smoothly morphs the flat grid into a circular/cylindrical layout (col→radius, row→angle), enabling tunnel and torus-like shapes
- Surface `z` computed from layered math functions (WhiteCap vocabulary):
  - **Crossing sine waves** — `sin(x·freq)·cos(y·freq+t)`
  - **Triangle wave ridges** — `triWave()` for sharper peaks than sine
  - **Square wave plateaus** — `sqWave()` for flat-top mesa/digital shapes
  - **Concentric ripples** — `sin(r·freq - t)`
  - **Spiral arms** — `sin(θ·arms + r·tightness - t)`
  - **Wyvill organic blobs** — 4 drifting metaball-like peaks using `Wyvill(r)` = `(1-r²)³` falloff, height driven by bass frequency bins
- **Audio analysis**: per-bin fast-attack/slow-decay smoothing, bass/mid/treble band extraction, spectral flux
- **Adaptive beat detection**: a beat is rising bass energy that exceeds its ~1 s running mean by `max(0.06, 1.5σ)`, with a 150 ms refractory period. Works on quiet and loud masters alike; steady tones don't fire
- **Edge falloff**: per-vertex alpha fades at grid boundaries (adapts to radial topology — Y-edge wraps in radial mode)
- **Two-tone color**: frequency-mapped hue gradient (bass=one color, treble=another) with per-vertex brightness from spectrum energy
- **32 presets** ordered as a curated 8-act visual journey (calm awakening → exploration → building energy → heat → peak intensity → exotic radial → digital → wind down), sequential cycling like WhiteCap's slideshow with smooth morphing transitions (~2.5s)
- Slideshow: auto-cycles every N seconds (default 15, `SetCycleInterval` clamps 3–600), sequential or shuffled; `SetAutoCycle(false)` locks the current preset; `SetPreset(i, immediate)` resumes a saved preset
- Camera orbits with beat-reactive shake, FOV per preset, gentle roll, and look-at drift
- **Integrated phases**: every preset-controlled speed (wave, ripple, spiral, warp, flow, camera orbit, hue cycling) advances a phase accumulator (`phase += dt * speed`) rather than computing `time * speed`. This keeps motion continuous while speeds morph — `time * speed` made transitions whip around harder the longer the visualizer ran. `time_` and phases wrap at 200π, so **every constant multiplier applied to them must be a multiple of 0.01** to stay continuous across the wrap
- **Frame-rate independence**: audio smoothing, beat decay and afterglow fade are tuned at 60 fps and converted with `1 - (1-k)^(dt·60)`, so 30/60/144 Hz look identical
- **Morph retargeting**: a transition starts from a snapshot of what's on screen (`fromPreset_`), so pressing next/prev/random mid-morph never pops. Hue morphs take the short way round the color wheel
- Random preset never repeats the current one

### Overlay (`overlay.h`, `overlay.cpp`)
- Vector stroke font (A–Z, 0–9, common punctuation) on a 4×6 grid, drawn as line lists through the wireframe pipeline — glowing text in the same style as the visuals, no font files or GDI/DirectWrite
- Status message (lower third, fade in → hold → fade out) and a toggleable help panel; text scales down to fit any window width
- Every preset name must be drawable — `EveryPresetNameIsDrawable` fails if a new preset uses a character without a glyph

### Shaders (`shaders.h`)
- `g_wireframeVS` / `g_wireframePS` — transform vertices by view-proj matrix, pass-through per-vertex color
- `g_fullscreenVS` / `g_fadePS` — fullscreen triangle from `SV_VertexID`, samples previous frame with fade alpha

## Build

**Requirements:** Visual Studio 2022 (toolset v143), Windows SDK, CMake 3.20+

```powershell
# Generate VS solution
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release

# Output: build/bin/x64/vis_ombro.dll  (build/bin/x86/ for -A Win32)
# Deploy to Cabrio's Plugins/ directory
```

For x86: use `-A Win32` instead of `-A x64`.

**Linked libraries:** `d3d11.lib`, `dxgi.lib`, `d3dcompiler.lib`, `user32.lib`, `gdi32.lib`

The C/C++ runtime is linked statically (`/MT`) so users don't need the VC++ Redistributable. MSVC builds use `/W4 /sdl /guard:cf /utf-8 /permissive-` and link with `/GUARD:CF`.

**Cross-compiling from Linux** (compile checks; CI runs this with `-Werror`):

```bash
# toolchain file: CMAKE_SYSTEM_NAME=Windows, compilers/windres = x86_64-w64-mingw32-* (or i686-w64-mingw32-*)
cmake -S . -B build-mingw -DCMAKE_TOOLCHAIN_FILE=mingw.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-mingw
```

## Tests

```bash
cmake -S tests -B build-tests && cmake --build build-tests && ctest --test-dir build-tests --output-on-failure
```

Platform-free (the engine and overlay only depend on `vertex.h`); ~40 s in Release because some tests simulate minutes of playback. CI runs them with GCC (`-Werror`) and MSVC. They have also been run clean under ASan/UBSan. Covers: finite output under extreme input, motion continuity as uptime grows, no pop on mid-morph retarget, frame-rate independence (fade, beats), slideshow (sequential, lock, shuffle, random), beat detection (typical, quiet master, steady tone, silence, fast roll), overlay geometry and fitting.

The Win32 layer (`plugin.cpp`, `config.cpp`, `renderer.cpp`) has no automated runtime tests — Wine does not start in the cloud dev container — so changes there need a manual check in a real host.

To bump the version, edit `src/version.h` only — the DLL description, config dialog and VERSIONINFO all read from it.

## Plugin Contract Summary

| Callback | Thread | Purpose |
|----------|--------|---------|
| `Init`   | Vis thread | Create window, init D3D11, set spectrumNch/waveformNch/delayMs |
| `Render` | Vis thread | Read audio data, update surface, draw frame. Return 0 to continue, 1 to stop |
| `Quit`   | Vis thread | Destroy window, release D3D11 resources |
| `Config` | UI thread  | Show configuration dialog |

Audio data: `spectrumData[2][576]` (frequency bins 0–255) and `waveformData[2][576]` (PCM samples), filled by host before each `Render` call.

## Controls

| Key | Action |
|-----|--------|
| Left/Right Arrow | Previous/next preset |
| Space | Random preset |
| Scroll Lock | Lock / unlock the current preset (session only) |
| F1 | Show / hide the controls help |
| F2 | Show the current preset name |
| F11 / Double-click | Toggle fullscreen |
| Escape | Exit fullscreen, or close visualization |

Unhandled keystrokes are forwarded to the host window for media playback control — avoid binding letter keys (Winamp uses Z/X/C/V/B, L, J…).

Options are set in the host's plugin config ("Configure" button), which opens the Ombro Settings dialog.

## License

AGPL-3.0 — all source files must be compatible with this license. Any new dependencies must have AGPL-3.0-compatible licenses (MIT, BSD, Apache-2.0, etc. are fine).

## Development Guidelines

### Git Conventions
- Default branch: `main`
- Clear, concise commit messages describing the "why"
- One logical change per commit

### Code Style
- C++17 with Win32/COM idioms for D3D11 code
- RAII where practical; `SafeRelease` helper for COM pointers
- Namespace `ombro` for all non-plugin-interface code
- Keep surface math readable — each term on its own line with a comment
- Prefer embedded shader strings over separate `.hlsl` files (simpler deployment)

### AI Assistant Notes
- Always read files before editing
- This is a Windows-only project (Win32 DLL, D3D11) — it won't build natively on Linux, but it cross-compiles with MinGW-w64 (see Build). `visualization.cpp` has no Windows dependencies beyond `Vertex`, so it can be exercised natively with a stub `renderer.h`
- The plugin interface structs in `plugin.h` must match the Winamp/Cabrio ABI exactly — do not modify field order, sizes, or alignment
- Do not add unnecessary abstractions; the renderer and visualization are intentionally simple classes
- Respect the AGPL-3.0 license when suggesting dependencies
