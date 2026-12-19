// Ombro — engine and overlay tests (platform-free; build with tests/CMakeLists.txt)
// AGPL-3.0 License

#include "visualization.h"
#include "overlay.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <set>
#include <vector>

using namespace ombro;

// ------------------------------------------------------------
// Minimal test harness
// ------------------------------------------------------------

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_failures; \
    printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

#define CHECK_MSG(cond, ...) do { ++g_checks; if (!(cond)) { ++g_failures; \
    printf("    FAIL %s:%d: %s — ", __FILE__, __LINE__, #cond); printf(__VA_ARGS__); printf("\n"); } } while (0)

struct TestCase { const char* name; std::function<void()> fn; };
static std::vector<TestCase>& Registry() { static std::vector<TestCase> r; return r; }
struct Registrar { Registrar(const char* n, std::function<void()> f) { Registry().push_back({n, f}); } };
#define TEST(name) static void name(); static Registrar reg_##name(#name, name); static void name()

// ------------------------------------------------------------
// Audio fixtures
// ------------------------------------------------------------

struct Audio {
    unsigned char spectrum[2][576];
    unsigned char waveform[2][576];
    Audio() { Fill(0, 0, 128); }
    void Fill(int bass, int rest, int wave) {
        for (int c = 0; c < 2; c++) for (int i = 0; i < 576; i++) {
            spectrum[c][i] = (unsigned char)(i < 16 ? bass : rest);
            waveform[c][i] = (unsigned char)wave;
        }
    }
};

static unsigned g_seed = 12345;
static int Rand() { g_seed = g_seed * 1103515245u + 12345u; return (int)((g_seed >> 16) & 0x7FFF); }

static void RandomMusic(Audio& a, int frame) {
    for (int c = 0; c < 2; c++) for (int i = 0; i < 576; i++) {
        a.spectrum[c][i] = (unsigned char)(i < 256 ? (Rand() % 200) * (256 - i) / 256 : 0);
        a.waveform[c][i] = (unsigned char)(128 + 100 * sinf(i * 0.1f + frame * 0.05f));
    }
}

// Largest per-vertex XY movement between two frames
static float MaxJump(const std::vector<Vertex>& a, const Vertex* b) {
    float m = 0;
    for (size_t i = 0; i < a.size(); i++)
        m = fmaxf(m, fabsf(a[i].x - b[i].x) + fabsf(a[i].z - b[i].z));
    return m;
}

static bool AllFinite(const Visualization& v) {
    const Vertex* vs = v.GetVertices();
    for (int i = 0; i < v.GetVertexCount(); i++) {
        const float* f = &vs[i].x;
        for (int k = 0; k < 7; k++) if (!std::isfinite(f[k])) return false;
    }
    float m[16];
    v.GetViewProjectionMatrix(m, 16.0f / 9.0f);
    for (float x : m) if (!std::isfinite(x)) return false;
    return std::isfinite(v.GetFadeAmount());
}

// ------------------------------------------------------------
// Robustness
// ------------------------------------------------------------

TEST(NoNonFiniteValuesUnderExtremeInput) {
    struct Case { const char* name; int bass, rest, wave; };
    const Case cases[] = {{"silence", 0, 0, 128}, {"full scale", 255, 255, 255},
                          {"zero waveform", 0, 0, 0}, {"bass only", 255, 0, 128}};
    const float dts[] = {1.0f / 60.0f, 0.0f, 0.1f, 1e-6f, 1.0f / 240.0f};
    for (const Case& c : cases) {
        Visualization v; v.Init();
        Audio a; a.Fill(c.bass, c.rest, c.wave);
        bool ok = true;
        for (int f = 0; f < 1500 && ok; f++) {
            v.Update(dts[f % 5], a.spectrum, a.waveform);
            if (f % 47 == 0) v.NextPreset();        // visit every preset, mid-morph
            ok = AllFinite(v);
        }
        CHECK_MSG(ok, "non-finite output with %s input", c.name);
    }
}

TEST(NegativeAndNaNDeltaTimeAreIgnored) {
    Visualization v; v.Init();
    Audio a; RandomMusic(a, 0);
    v.Update(-1.0f, a.spectrum, a.waveform);
    v.Update(NAN, a.spectrum, a.waveform);
    CHECK(AllFinite(v));
}

// ------------------------------------------------------------
// Motion continuity (regression: time*speed made morphs whip around)
// ------------------------------------------------------------

TEST(TransitionsStaySmoothAsUptimeGrows) {
    Visualization v; v.Init();
    v.SetCycleInterval(3.0f);                       // many transitions
    Audio a;
    std::vector<Vertex> prev(v.GetVertexCount());
    float early = 0, late = 0;
    const float dt = 1.0f / 60.0f;
    const int frames = 60 * 60 * 3;                 // 3 minutes
    for (int f = 0; f < frames; f++) {
        RandomMusic(a, f);
        v.Update(dt, a.spectrum, a.waveform);
        if (f > 0) {
            float j = MaxJump(prev, v.GetVertices());
            if (f > 60 && f < 60 * 60) early = fmaxf(early, j);
            if (f > 60 * 60 * 2)       late  = fmaxf(late, j);
        }
        memcpy(prev.data(), v.GetVertices(), prev.size() * sizeof(Vertex));
    }
    CHECK_MSG(late < early * 1.5f + 0.005f, "max jump grew from %.4f (minute 1) to %.4f (minute 3)", early, late);
    CHECK_MSG(late < 0.05f, "max per-frame jump %.4f", late);
}

TEST(ChangingPresetMidMorphDoesNotPop) {
    Visualization v; v.Init();
    v.SetAutoCycle(false);
    Audio a; a.Fill(120, 60, 128);
    std::vector<Vertex> prev(v.GetVertexCount());
    const float dt = 1.0f / 60.0f;
    for (int f = 0; f < 120; f++) v.Update(dt, a.spectrum, a.waveform);

    float steady = 0, atSwitch = 0;
    v.NextPreset();
    for (int f = 0; f < 150; f++) {
        memcpy(prev.data(), v.GetVertices(), prev.size() * sizeof(Vertex));
        if (f == 60) v.NextPreset();                // retarget halfway through
        if (f == 90) v.RandomPreset();              // and again
        v.Update(dt, a.spectrum, a.waveform);
        float j = MaxJump(prev, v.GetVertices());
        if (f == 60 || f == 90) atSwitch = fmaxf(atSwitch, j);
        else                    steady = fmaxf(steady, j);
    }
    CHECK_MSG(atSwitch <= steady * 2.0f + 0.002f, "jump at retarget %.4f vs normal %.4f", atSwitch, steady);
}

// ------------------------------------------------------------
// Frame-rate independence
// ------------------------------------------------------------

TEST(AfterglowFadeMatchesAcrossFrameRates) {
    Audio a;
    float retained[3];
    const float rates[3] = {30.0f, 60.0f, 144.0f};
    for (int r = 0; r < 3; r++) {
        Visualization v; v.Init();
        v.Update(1.0f / rates[r], a.spectrum, a.waveform);
        // Fraction of the image left after 1/60 s of frames
        retained[r] = powf(1.0f - v.GetFadeAmount(), rates[r] / 60.0f);
    }
    CHECK_MSG(fabsf(retained[0] - retained[1]) < 1e-3f && fabsf(retained[2] - retained[1]) < 1e-3f,
              "retained per 1/60 s: 30fps=%.4f 60fps=%.4f 144fps=%.4f", retained[0], retained[1], retained[2]);
}

// ------------------------------------------------------------
// Slideshow
// ------------------------------------------------------------

TEST(AutoCycleAdvancesSequentially) {
    Visualization v; v.Init();
    v.SetCycleInterval(5.0f);
    Audio a;
    std::vector<int> seen;
    for (int f = 0; f < 60 * 31; f++) {
        v.Update(1.0f / 60.0f, a.spectrum, a.waveform);
        if (seen.empty() || seen.back() != v.GetPresetIndex()) seen.push_back(v.GetPresetIndex());
    }
    CHECK_MSG(seen.size() >= 5, "only %zu presets shown in 31 s at 5 s each", seen.size());
    for (size_t i = 1; i < seen.size(); i++)
        CHECK(seen[i] == (seen[i - 1] + 1) % Visualization::GetPresetCount());
}

TEST(LockHoldsCurrentPreset) {
    Visualization v; v.Init();
    v.SetCycleInterval(3.0f);
    v.SetAutoCycle(false);
    Audio a;
    for (int f = 0; f < 60 * 30; f++) v.Update(1.0f / 60.0f, a.spectrum, a.waveform);
    CHECK(v.GetPresetIndex() == 0);
    v.SetAutoCycle(true);
    for (int f = 0; f < 60 * 4; f++) v.Update(1.0f / 60.0f, a.spectrum, a.waveform);
    CHECK(v.GetPresetIndex() == 1);
}

TEST(ShuffleNeverRepeatsBackToBack) {
    Visualization v; v.Init();
    v.SetCycleInterval(3.0f);
    v.SetShuffle(true);
    Audio a;
    std::vector<int> seen;
    for (int f = 0; f < 60 * 120; f++) {
        v.Update(1.0f / 60.0f, a.spectrum, a.waveform);
        if (seen.empty() || seen.back() != v.GetPresetIndex()) seen.push_back(v.GetPresetIndex());
    }
    CHECK_MSG(seen.size() >= 15, "only %zu presets in 2 min", seen.size());
    bool sequential = true;
    for (size_t i = 1; i < seen.size(); i++)
        if (seen[i] != (seen[i - 1] + 1) % Visualization::GetPresetCount()) sequential = false;
    CHECK_MSG(!sequential, "shuffle produced the sequential order");
}

TEST(RandomPresetNeverRepeatsAndReachesAll) {
    Visualization v; v.Init();
    std::set<int> reached;
    int prev = v.GetPresetIndex();
    for (int i = 0; i < 2000; i++) {
        v.RandomPreset();
        CHECK(v.GetPresetIndex() != prev);
        prev = v.GetPresetIndex();
        reached.insert(prev);
    }
    CHECK_MSG((int)reached.size() == Visualization::GetPresetCount(),
              "reached %zu of %d presets", reached.size(), Visualization::GetPresetCount());
}

TEST(SetPresetAndIntervalValidateInput) {
    Visualization v; v.Init();
    v.ConsumePresetChanged();
    v.SetPreset(7, true);
    CHECK(v.GetPresetIndex() == 7);
    CHECK(v.ConsumePresetChanged());
    CHECK(!v.ConsumePresetChanged());
    v.SetPreset(-3, true);
    CHECK(v.GetPresetIndex() == 0);
    v.SetPreset(99999, true);
    CHECK(v.GetPresetIndex() == 0);

    v.SetCycleInterval(0.0f);   CHECK(v.GetCycleInterval() == 3.0f);
    v.SetCycleInterval(NAN);    CHECK(v.GetCycleInterval() == 3.0f);
    v.SetCycleInterval(1e9f);   CHECK(v.GetCycleInterval() == 600.0f);
    v.SetCycleInterval(42.0f);  CHECK(v.GetCycleInterval() == 42.0f);
}

TEST(NextAndPrevWrapAround) {
    Visualization v; v.Init();
    v.PrevPreset();
    CHECK(v.GetPresetIndex() == Visualization::GetPresetCount() - 1);
    v.NextPreset();
    CHECK(v.GetPresetIndex() == 0);
}

// ------------------------------------------------------------
// Beat detection
// ------------------------------------------------------------

// Kick drum: bass at `kick` for 3 frames every beat, `bed` otherwise
static uint32_t CountBeats(int kick, int bed, float bpm, float seconds, float fps) {
    Visualization v; v.Init();
    Audio a;
    const float dt = 1.0f / fps;
    const float period = 60.0f / bpm;
    float t = 0;
    for (int f = 0; f < (int)(seconds * fps); f++, t += dt) {
        float phase = fmodf(t, period);
        a.Fill(phase < 0.05f ? kick : bed, bed / 2, 128);
        v.Update(dt, a.spectrum, a.waveform);
    }
    return v.GetBeatCount();
}

TEST(DetectsKicksAtTypicalLevel) {
    uint32_t n = CountBeats(220, 40, 120.0f, 20.0f, 60.0f);    // expect ~40
    CHECK_MSG(n >= 36 && n <= 42, "detected %u beats, expected ~40", n);
}

TEST(DetectsKicksInQuietMaster) {
    // Quiet kicks a fixed derivative threshold (0.12) missed entirely
    uint32_t n = CountBeats(45, 5, 120.0f, 20.0f, 60.0f);
    CHECK_MSG(n >= 36 && n <= 42, "detected %u beats in a quiet master, expected ~40", n);
}

TEST(BeatDetectionIsFrameRateIndependent) {
    uint32_t n60 = CountBeats(220, 40, 128.0f, 20.0f, 60.0f);
    uint32_t n144 = CountBeats(220, 40, 128.0f, 20.0f, 144.0f);
    CHECK_MSG(abs((int)n60 - (int)n144) <= 2, "60 fps: %u beats, 144 fps: %u beats", n60, n144);
}

TEST(NoBeatsFromSteadyOrSilentAudio) {
    // Steady loud bass: after the detector settles, nothing should fire
    Visualization v; v.Init();
    Audio a; a.Fill(230, 120, 128);
    for (int f = 0; f < 60 * 3; f++) v.Update(1.0f / 60.0f, a.spectrum, a.waveform);
    uint32_t settled = v.GetBeatCount();
    for (int f = 0; f < 60 * 10; f++) v.Update(1.0f / 60.0f, a.spectrum, a.waveform);
    CHECK_MSG(v.GetBeatCount() == settled, "steady tone fired %u beats", v.GetBeatCount() - settled);

    CHECK(CountBeats(0, 0, 120.0f, 10.0f, 60.0f) == 0);
}

TEST(FastRollDoesNotDoubleFire) {
    // 400 BPM "roll" is faster than the refractory period allows
    uint32_t n = CountBeats(220, 20, 600.0f, 10.0f, 60.0f);
    CHECK_MSG(n <= (uint32_t)(10.0f / 0.15f) + 1, "%u beats in 10 s", n);
}

// ------------------------------------------------------------
// Overlay
// ------------------------------------------------------------

TEST(EveryPresetNameIsDrawable) {
    for (int i = 0; i < Visualization::GetPresetCount(); i++) {
        const char* name = Visualization::GetPresetName(i);
        for (const char* c = name; *c; ++c)
            CHECK_MSG(Overlay::HasGlyph(*c), "preset \"%s\" uses undrawable '%c'", name, *c);
    }
}

TEST(OverlayGeometryIsValid) {
    Overlay o;
    CHECK(!o.Build(1920, 1080));                    // nothing to show yet
    o.ShowMessage("NEBULA   5/32\nSECOND LINE", 2.0f);
    o.ToggleHelp();
    o.Update(0.5f);
    CHECK(o.Build(1920, 1080));
    CHECK(o.GetIndexCount() % 2 == 0);
    bool inRange = true, onScreen = true;
    for (int i = 0; i < o.GetIndexCount(); i++)
        if (o.GetIndices()[i] >= (uint32_t)o.GetVertexCount()) inRange = false;
    for (int i = 0; i < o.GetVertexCount(); i++) {
        const Vertex& v = o.GetVertices()[i];
        if (v.x < 0 || v.x > 1920 || v.y < 0 || v.y > 1080) onScreen = false;
    }
    CHECK(inRange);
    CHECK(onScreen);
    CHECK(!o.Build(0, 0));
}

TEST(OverlayMessageFadesOut) {
    Overlay o;
    o.ShowMessage("HELLO", 1.0f);
    o.Update(0.6f);
    CHECK(o.Build(800, 600));
    o.Update(3.0f);                                 // past fade-in + hold + fade-out
    CHECK(!o.Build(800, 600));
}

TEST(OverlayFitsNarrowWindows) {
    Overlay o;
    o.ShowMessage("A VERY LONG STATUS MESSAGE THAT WOULD NOT FIT A SMALL WINDOW", 2.0f);
    o.ToggleHelp();
    o.Update(1.0f);
    CHECK(o.Build(320, 240));
    for (int i = 0; i < o.GetVertexCount(); i++) {
        const Vertex& v = o.GetVertices()[i];
        CHECK_MSG(v.x >= 0 && v.x <= 320, "vertex x=%.1f outside 320 px window", v.x);
        if (!(v.x >= 0 && v.x <= 320)) break;
    }
}

// ------------------------------------------------------------

int main(int argc, char** argv) {
    const char* filter = argc > 1 ? argv[1] : nullptr;
    int run = 0;
    for (const TestCase& t : Registry()) {
        if (filter && !strstr(t.name, filter)) continue;
        int before = g_failures;
        printf("[ RUN  ] %s\n", t.name);
        t.fn();
        printf("[ %s ] %s\n", g_failures == before ? " OK " : "FAIL", t.name);
        ++run;
    }
    printf("\n%d tests, %d checks, %d failures\n", run, g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
