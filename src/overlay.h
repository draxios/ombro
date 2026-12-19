#pragma once
// Ombro — on-screen display (preset names, status messages, help) drawn as
// glowing vector strokes, in keeping with the wireframe look. Platform-free:
// produces line-list geometry that the renderer draws after the afterglow
// composite, so text never smears into the trails.

#include "vertex.h"
#include <cstdint>
#include <string>
#include <vector>

namespace ombro {

class Overlay {
public:
    // Show a status message (may contain '\n') near the bottom of the screen.
    // Fades in, holds for holdSeconds, then fades out. Replaces any current message.
    void ShowMessage(const char* text, float holdSeconds = 2.5f);

    // Help panel listing the controls; stays up until toggled off.
    void ToggleHelp() { helpVisible_ = !helpVisible_; }
    bool IsHelpVisible() const { return helpVisible_; }

    void Update(float dt);

    // Build line geometry for a screen of width x height pixels.
    // Returns false when there is nothing visible to draw.
    bool Build(int width, int height);

    const Vertex*   GetVertices() const { return vertices_.data(); }
    int             GetVertexCount() const { return (int)vertices_.size(); }
    const uint32_t* GetIndices() const { return indices_.data(); }
    int             GetIndexCount() const { return (int)indices_.size(); }

    // Row-major matrix mapping pixel coordinates (origin top-left) to clip space,
    // in the same row-vector convention as the wireframe shader.
    void GetScreenMatrix(int width, int height, float* outMatrix) const;

    // Glyph coverage (tests use this to check every preset name is drawable)
    static bool HasGlyph(char c);

    // Text width in glyph units for a single line (6 units per character)
    static float LineWidthUnits(size_t len);

private:
    void AddText(const std::string& text, float centerX, float topY,
                 float pixelsPerUnit, float r, float g, float b, float a);
    void AddGlyph(char c, float x, float y, float s, float r, float g, float b, float a);
    float MessageAlpha() const;

    std::vector<Vertex>   vertices_;
    std::vector<uint32_t> indices_;

    std::string message_;
    float messageAge_ = 0;
    float messageHold_ = 0;

    bool  helpVisible_ = false;
    float helpAlpha_ = 0;
};

} // namespace ombro
