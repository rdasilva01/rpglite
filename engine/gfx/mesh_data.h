#pragma once

#include <cstdint>
#include <vector>

#include "engine/gfx/color.h"
#include "engine/math/vec.h"

namespace engine {

// Standard vertex for lit, flat-shaded geometry: 40 bytes. Faces don't share vertices,
// so each face has its own normal and the shading is flat.
struct LitVertex {
    Vec3 position;
    Vec3 normal;
    Vec2 uv;      // v = 0 is the texture image's top row
    float layer;  // texture array layer, or -1 to use `color` instead
    Rgba8 color;  // sRGB palette color, used when layer < 0
};

// How a face is painted: a texture layer, or a flat palette color when layer < 0.
struct Surface {
    Rgba8 color{255, 255, 255, 255};
    int layer = -1;
    float tileSize = 1.0f;  // world units per texture repeat
};

inline Surface flatSurface(Rgba8 color) {
    return {color, -1, 1.0f};
}

inline Surface texturedSurface(int layer, float tileSize = 1.0f) {
    return {Rgba8{255, 255, 255, 255}, layer, tileSize};
}

// CPU-side geometry, built with no GL calls and uploaded to the GPU later by Mesh.
// Fronts face counter-clockwise (GL default), and back faces are culled.
struct MeshData {
    std::vector<LitVertex> vertices;
    std::vector<std::uint32_t> indices;

    // Flat quad from four corners, given counter-clockwise as seen from the front: a is
    // bottom-left, b bottom-right, c top-right, d top-left. The texture appears upright
    // and repeats every surface.tileSize world units.
    void addQuad(Vec3 a, Vec3 b, Vec3 c, Vec3 d, const Surface& surface);
    // Axis-aligned box. Its 6 faces all point outward, and textures on its sides are upright.
    void addBox(Vec3 center, Vec3 halfExtents, const Surface& surface);

    void clear();
};

}  // namespace engine
