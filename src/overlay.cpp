// Ombro — vector-stroke on-screen display
// AGPL-3.0 License

#include "overlay.h"
#include <cctype>
#include <cmath>
#include <cstring>

namespace ombro {

// ============================================================
// Stroke font
//
// Each glyph lives on a 4 x 6 grid (x right, y down, origin top-left).
// A glyph is one or more polylines separated by '|'; each polyline is a
// list of "x y" digit pairs. Characters advance 6 units.
// ============================================================

struct Glyph { char c; const char* strokes; };

static const Glyph g_glyphs[] = {
    {'A', "0 6 0 2 2 0 4 2 4 6|0 3 4 3"},
    {'B', "0 6 0 0 3 0 4 1 4 2 3 3 0 3|3 3 4 4 4 5 3 6 0 6"},
    {'C', "4 1 3 0 1 0 0 1 0 5 1 6 3 6 4 5"},
    {'D', "0 0 0 6 3 6 4 5 4 1 3 0 0 0"},
    {'E', "4 0 0 0 0 6 4 6|0 3 3 3"},
    {'F', "4 0 0 0 0 6|0 3 3 3"},
    {'G', "4 1 3 0 1 0 0 1 0 5 1 6 3 6 4 5 4 3 2 3"},
    {'H', "0 0 0 6|4 0 4 6|0 3 4 3"},
    {'I', "1 0 3 0|2 0 2 6|1 6 3 6"},
    {'J', "4 0 4 5 3 6 1 6 0 5"},
    {'K', "0 0 0 6|4 0 0 4|1 3 4 6"},
    {'L', "0 0 0 6 4 6"},
    {'M', "0 6 0 0 2 3 4 0 4 6"},
    {'N', "0 6 0 0 4 6 4 0"},
    {'O', "1 0 3 0 4 1 4 5 3 6 1 6 0 5 0 1 1 0"},
    {'P', "0 6 0 0 3 0 4 1 4 2 3 3 0 3"},
    {'Q', "1 0 3 0 4 1 4 5 3 6 1 6 0 5 0 1 1 0|2 4 4 6"},
    {'R', "0 6 0 0 3 0 4 1 4 2 3 3 0 3|2 3 4 6"},
    {'S', "4 1 3 0 1 0 0 1 0 2 1 3 3 3 4 4 4 5 3 6 1 6 0 5"},
    {'T', "0 0 4 0|2 0 2 6"},
    {'U', "0 0 0 5 1 6 3 6 4 5 4 0"},
    {'V', "0 0 2 6 4 0"},
    {'W', "0 0 1 6 2 3 3 6 4 0"},
    {'X', "0 0 4 6|4 0 0 6"},
    {'Y', "0 0 2 3 4 0|2 3 2 6"},
    {'Z', "0 0 4 0 0 6 4 6"},
    {'0', "1 0 3 0 4 1 4 5 3 6 1 6 0 5 0 1 1 0|4 1 0 5"},
    {'1', "1 1 2 0 2 6|1 6 3 6"},
    {'2', "0 1 1 0 3 0 4 1 4 2 0 6 4 6"},
    {'3', "0 1 1 0 3 0 4 1 4 2 3 3 4 4 4 5 3 6 1 6 0 5|1 3 3 3"},
    {'4', "3 6 3 0 0 4 4 4"},
    {'5', "4 0 0 0 0 3 3 3 4 4 4 5 3 6 0 6"},
    {'6', "4 1 3 0 1 0 0 1 0 5 1 6 3 6 4 5 4 4 3 3 0 3"},
    {'7', "0 0 4 0 1 6"},
    {'8', "1 0 3 0 4 1 4 2 3 3 1 3 0 2 0 1 1 0|1 3 0 4 0 5 1 6 3 6 4 5 4 4 3 3"},
    {'9', "4 3 1 3 0 2 0 1 1 0 3 0 4 1 4 5 3 6 1 6"},
    {'-', "1 3 3 3"},
    {'+', "2 1 2 5|0 3 4 3"},
    {'.', "2 5 2 6"},
    {',', "2 5 1 6"},
    {':', "2 1 2 2|2 4 2 5"},
    {'/', "0 6 4 0"},
    {'(', "3 0 1 2 1 4 3 6"},
    {')', "1 0 3 2 3 4 1 6"},
    {'\'', "2 0 2 2"},
    {'!', "2 0 2 4|2 5 2 6"},
    {'?', "0 1 1 0 3 0 4 1 4 2 2 3 2 4|2 5 2 6"},
    {'&', "4 6 0 2 0 1 1 0 2 0 3 1 3 2 0 4 0 5 1 6 2 6 4 4"},
};

static const float GLYPH_ADVANCE = 6.0f;   // units per character
static const float LINE_HEIGHT   = 10.0f;  // units per line

static const char* FindGlyph(char c) {
    c = (char)toupper((unsigned char)c);
    for (const Glyph& g : g_glyphs)
        if (g.c == c) return g.strokes;
    return nullptr;
}

bool Overlay::HasGlyph(char c) {
    return c == ' ' || FindGlyph(c) != nullptr;
}

float Overlay::LineWidthUnits(size_t len) {
    if (len == 0) return 0;
    // Last glyph is 4 units wide, not a full advance
    return (float)(len - 1) * GLYPH_ADVANCE + 4.0f;
}

// ============================================================
// State
// ============================================================

static const float FADE_IN  = 0.25f;
static const float FADE_OUT = 0.8f;
static const float HELP_FADE_RATE = 4.0f;  // alpha per second

void Overlay::ShowMessage(const char* text, float holdSeconds) {
    message_ = text ? text : "";
    messageAge_ = 0;
    messageHold_ = holdSeconds > 0 ? holdSeconds : 0;
}

void Overlay::Update(float dt) {
    if (!(dt >= 0.0f)) dt = 0.0f;
    if (!message_.empty()) {
        messageAge_ += dt;
        if (messageAge_ > FADE_IN + messageHold_ + FADE_OUT) message_.clear();
    }
    float target = helpVisible_ ? 1.0f : 0.0f;
    float step = HELP_FADE_RATE * dt;
    if (helpAlpha_ < target) helpAlpha_ = fminf(target, helpAlpha_ + step);
    else                     helpAlpha_ = fmaxf(target, helpAlpha_ - step);
}

float Overlay::MessageAlpha() const {
    if (message_.empty()) return 0;
    float t = messageAge_;
    if (t < FADE_IN) return t / FADE_IN;
    t -= FADE_IN;
    if (t < messageHold_) return 1.0f;
    t -= messageHold_;
    return fmaxf(0.0f, 1.0f - t / FADE_OUT);
}

// ============================================================
// Geometry
// ============================================================

void Overlay::AddGlyph(char c, float x, float y, float s,
                       float r, float g, float b, float a) {
    const char* strokes = FindGlyph(c);
    if (!strokes) return;

    // Draw each stroke twice, offset by one pixel, so 1-px lines read as bold
    for (int pass = 0; pass < 2; pass++) {
        float ox = (float)pass, oy = 0.0f;
        const char* p = strokes;
        bool firstPoint = true;
        while (*p) {
            if (*p == '|') { firstPoint = true; ++p; continue; }
            if (*p == ' ') { ++p; continue; }
            // Read an "x y" pair of single digits
            float gx = (float)(*p - '0'); ++p;
            while (*p == ' ') ++p;
            if (!*p || *p == '|') break;    // malformed — stop this glyph
            float gy = (float)(*p - '0'); ++p;

            uint32_t idx = (uint32_t)vertices_.size();
            vertices_.push_back({x + gx * s + ox, y + gy * s + oy, 0.0f, r, g, b, a});
            if (!firstPoint) {
                indices_.push_back(idx - 1);
                indices_.push_back(idx);
            }
            firstPoint = false;
        }
    }
}

void Overlay::AddText(const std::string& text, float centerX, float topY,
                      float s, float r, float g, float b, float a) {
    size_t start = 0;
    int line = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        size_t len = end - start;
        float width = LineWidthUnits(len) * s;
        float x = centerX - width * 0.5f;
        float y = topY + line * LINE_HEIGHT * s;
        for (size_t i = 0; i < len; i++)
            AddGlyph(text[start + i], x + (float)i * GLYPH_ADVANCE * s, y, s, r, g, b, a);
        start = end + 1;
        ++line;
    }
}

static const char* const HELP_TEXT =
    "OMBRO CONTROLS\n"
    "\n"
    "LEFT / RIGHT     PREVIOUS / NEXT PRESET\n"
    "SPACE            RANDOM PRESET         \n"
    "SCROLL LOCK      LOCK CURRENT PRESET   \n"
    "F2               SHOW PRESET NAME      \n"
    "F11 / DBL-CLICK  TOGGLE FULLSCREEN     \n"
    "ESC              EXIT FULLSCREEN, CLOSE\n"
    "F1               HIDE THIS HELP        ";

bool Overlay::Build(int width, int height) {
    vertices_.clear();
    indices_.clear();
    if (width <= 0 || height <= 0) return false;

    float h = (float)height;

    // Help panel: centered, sized so the longest line fits the screen width
    if (helpAlpha_ > 0.001f) {
        float maxLineUnits = 0;
        int lines = 0;
        for (const char* p = HELP_TEXT; ; ) {
            const char* nl = strchr(p, '\n');
            size_t len = nl ? (size_t)(nl - p) : strlen(p);
            maxLineUnits = fmaxf(maxLineUnits, LineWidthUnits(len));
            ++lines;
            if (!nl) break;
            p = nl + 1;
        }
        // Always fit the width, however small the window (tiny docked vis windows)
        float s = fminf(h / 70.0f, (float)width * 0.9f / maxLineUnits);
        float blockH = (lines - 1) * LINE_HEIGHT * s + 6.0f * s;
        AddText(HELP_TEXT, width * 0.5f, (h - blockH) * 0.5f, s,
                0.75f, 0.9f, 1.0f, helpAlpha_ * 0.9f);
    }

    // Status message / preset name: lower third
    float a = MessageAlpha();
    if (a > 0.001f) {
        float s = fmaxf(h / 160.0f, 2.0f);
        // Shrink long messages to fit
        size_t longest = 0, cur = 0;
        for (char c : message_) { if (c == '\n') { cur = 0; } else if (++cur > longest) longest = cur; }
        float units = LineWidthUnits(longest);
        if (units * s > width * 0.9f) s = width * 0.9f / units;
        AddText(message_, width * 0.5f, h * 0.78f, s, 0.7f, 0.95f, 1.0f, a);
    }

    return !indices_.empty();
}

void Overlay::GetScreenMatrix(int width, int height, float* m) const {
    float w = width > 0 ? (float)width : 1.0f;
    float h = height > 0 ? (float)height : 1.0f;
    // Row-vector convention: clip = [x y z 1] * M
    const float mat[16] = {
        2.0f / w,  0,          0, 0,
        0,         -2.0f / h,  0, 0,
        0,         0,          0, 0,
        -1.0f,     1.0f,       0.5f, 1,
    };
    memcpy(m, mat, sizeof(mat));
}

} // namespace ombro
