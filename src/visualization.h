#pragma once
// Ombro — Wireframe math-soundscape visualization engine

#include "vertex.h"
#include <vector>
#include <cstdint>

namespace ombro {

// Grid dimensions for the wireframe mesh
static const int GRID_SIZE = 80;
static const int GRID_VERTICES = GRID_SIZE * GRID_SIZE;
static const int GRID_LINES = 2 * GRID_SIZE * (GRID_SIZE - 1);
static const int GRID_INDICES = GRID_LINES * 2;

struct AudioData {
    float bass;
    float mid;
    float treble;
    float totalEnergy;
    float beatIntensity;
    float spectralFlux;

    float spectrum[256];
    float waveform[576];
};

struct Preset {
    const char* name;

    // Surface: crossing sine waves
    float waveFreqX, waveFreqY;
    float waveSpeedX, waveSpeedY;
    float waveAmp;

    // Surface: triangle wave ridges (sharper than sine)
    float triWaveAmp;

    // Surface: square wave plateaus (flat-top mesas)
    float sqWaveAmp;

    // Surface: concentric ripple
    float rippleFreq, rippleSpeed, rippleAmp;

    // Surface: spiral arms
    float spiralArms, spiralTightness, spiralSpeed, spiralAmp;

    // Spectrum-driven displacement (WhiteCap signature)
    float spectrumScale;
    float spectrumExponent;

    // Waveform overlay
    float waveformScale;

    // Wyvill organic blob peaks — smooth metaball-like bumps driven by bass
    float wyvillScale;

    // Grid XY warping — organic flowing distortion
    float warpAmountX, warpAmountY;
    float warpFreqX, warpFreqY;
    float warpSpeed;

    // Flow field — directional streaming displacement
    float flowAngle;            // flow direction in radians
    float flowSpeed;            // flow animation speed
    float flowScale;            // displacement amplitude

    // Surface topology — 0 = flat grid, 1 = radial/circular
    float radialMix;

    // Audio reactivity
    float bassScale;
    float trebleDetail;
    float amplitude;

    // Edge falloff
    float edgeFalloff;

    // Color: two-tone (bass hue → treble hue)
    float hueLow;
    float hueHigh;
    float hueSpeed;
    float saturation;
    float brightness;
    float glowIntensity;

    // Camera
    float camDist;
    float camHeight;
    float camSpeed;
    float camFOV;
    float camShake;
    float camTilt;

    // Afterglow
    float fadeAmount;
};

class Visualization {
public:
    void Init();
    void Update(float deltaTime,
                const unsigned char spectrum[2][576],
                const unsigned char waveform[2][576]);

    const Vertex* GetVertices() const { return vertices_.data(); }
    int GetVertexCount() const { return (int)vertices_.size(); }
    const uint32_t* GetIndices() const { return indices_.data(); }
    int GetIndexCount() const { return (int)indices_.size(); }

    void GetViewProjectionMatrix(float* outMatrix, float aspectRatio) const;
    float GetFadeAmount() const;

    void NextPreset();
    void PrevPreset();
    void RandomPreset();
    const char* GetCurrentPresetName() const;

    // True once after the displayed preset changes (for window title / OSD)
    bool ConsumePresetChanged();

    // --- Slideshow control (WhiteCap-style config cycling) ---
    // Auto-cycle off = the current preset stays until the user changes it.
    void SetAutoCycle(bool on) { autoCycle_ = on; presetTimer_ = 0; }
    bool GetAutoCycle() const { return autoCycle_; }
    // Seconds each preset is shown before morphing on (clamped to 3..600)
    void SetCycleInterval(float seconds);
    float GetCycleInterval() const { return presetInterval_; }
    // Shuffle = auto-cycle picks a random preset instead of the next in the journey
    void SetShuffle(bool on) { shuffle_ = on; }
    bool GetShuffle() const { return shuffle_; }
    // Jump to a preset: immediately (e.g. resuming at startup) or via a morph
    void SetPreset(int index, bool immediate);
    // Index of the preset on screen (or being morphed to)
    int GetPresetIndex() const { return targetPreset_; }
    static int GetPresetCount();
    static const char* GetPresetName(int index);

    // Read-only access to the analyzed audio (diagnostics and tests)
    const AudioData& GetAudio() const { return audio_; }
    // Number of beats detected since Init (diagnostics and tests)
    uint32_t GetBeatCount() const { return beatCount_; }

private:
    void AnalyzeAudio(float dt,
                      const unsigned char spectrum[2][576],
                      const unsigned char waveform[2][576]);
    void AdvancePhases(float dt, const Preset& p);
    void GenerateSurface(const Preset& p);
    void ComputeCamera(float aspectRatio, float* outMatrix) const;
    void StartTransition(int target);
    int RandomOtherPreset();
    static Preset LerpPreset(const Preset& a, const Preset& b, float t);
    Preset GetActivePreset() const;

    static void HSVtoRGB(float h, float s, float v, float& r, float& g, float& b);
    static float Wyvill(float r);

    std::vector<Vertex>   vertices_;
    std::vector<uint32_t> indices_;

    AudioData audio_ = {};
    float prevBassEnergy_ = 0;
    float prevSpectrum_[256] = {};

    // Adaptive beat detector: running mean/variance of bass energy (~1 s window)
    float bassMean_ = 0;
    float bassVar_ = 0;
    float timeSinceBeat_ = 0;
    uint32_t beatCount_ = 0;

    // Free-running clock for fixed-rate motion. Wrapped (see Update) so float
    // precision never degrades during long sessions.
    float time_ = 0;
    float lastDt_ = 0;

    // Integrated phases for every preset-controlled speed. Using
    // phase += dt * speed (instead of time * speed) keeps motion continuous
    // while speeds morph between presets.
    struct Phases {
        float waveX, waveY, ripple, spiral, warp, flow, cam, hue;
    } phase_ = {};

    int currentPreset_ = 0;
    int targetPreset_ = 0;
    Preset fromPreset_ = {};   // snapshot of what was on screen when morph began
    float morphT_ = 1.0f;
    float presetTimer_ = 0;
    float presetInterval_ = 15.0f;
    bool autoCycle_ = true;
    bool shuffle_ = false;
    bool presetChanged_ = true;
    uint32_t rngState_ = 0x9E3779B9u;
};

} // namespace ombro
