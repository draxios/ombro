#pragma once
// Ombro — vertex format shared by the engine, overlay and renderer.
// Kept free of Windows headers so the engine can be built and tested anywhere.

namespace ombro {

struct Vertex {
    float x, y, z;
    float r, g, b, a;
};

} // namespace ombro
