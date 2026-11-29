#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "engine/gfx/color.h"
#include "engine/gfx/gl.h"
#include "engine/gfx/shader.h"
#include "engine/math/mat4.h"
#include "engine/math/vec.h"

namespace engine {

// One vertex of a blended effect: a world position and an sRGB color with alpha. 16 bytes.
struct FxVertex {
    Vec3 position;
    Rgba8 color;
};

// CPU-side list of unlit, blended triangles in world space for effects: camera-facing
// squares (particles), ribbons (weapon trails), rings. Pure (no GL), so it's testable;
// FxRenderer draws a whole batch in one call. Effects draw double-sided, so winding
// doesn't matter.
class FxBatch {
public:
    void clear();
    // A quad from four corners in order around it, one color or one per corner.
    void quad(Vec3 a, Vec3 b, Vec3 c, Vec3 d, Rgba8 color);
    void quad(Vec3 a, Vec3 b, Vec3 c, Vec3 d, Rgba8 ca, Rgba8 cb, Rgba8 cc, Rgba8 cd);
    // A square of side `size` centered on `center`, spanned by `right` and `up` (unit
    // vectors: the camera's, for a billboard).
    void square(Vec3 center, float size, Vec3 right, Vec3 up, Rgba8 color);

    const std::vector<FxVertex>& vertices() const { return vertices_; }
    const std::vector<std::uint32_t>& indices() const { return indices_; }
    std::size_t quadCount() const { return vertices_.size() / 4; }
    bool empty() const { return indices_.empty(); }

private:
    std::vector<FxVertex> vertices_;
    std::vector<std::uint32_t> indices_;
};

// Draws an FxBatch with shaders/fx.*: one draw call, alpha-blended, depth-tested without
// writing depth, both sides, with distance fog like the lit shaders. Draw it after the
// opaque scene.
class FxRenderer {
public:
    FxRenderer() = default;
    ~FxRenderer();
    FxRenderer(const FxRenderer&) = delete;
    FxRenderer& operator=(const FxRenderer&) = delete;

    // Keeps the old program if the new one fails (hot reload).
    bool load(const std::string& vertexPath, const std::string& fragmentPath);

    struct Frame {
        Mat4 viewProj;
        Vec3 eye;
        Vec3 fogColor;          // sRGB 0..1
        float fogStart = 1e6f;  // distance where fog begins
        float fogEnd = 2e6f;    // fully fogged
    };
    void draw(const FxBatch& batch, const Frame& frame);
    int lastDrawCalls() const { return drawCalls_; }

private:
    Shader shader_;
    GLint viewProj_ = -1, fogColor_ = -1, fogStart_ = -1, fogEnd_ = -1, cameraPos_ = -1;
    GLuint vao_ = 0, vbo_ = 0, ibo_ = 0;
    int drawCalls_ = 0;
};

}  // namespace engine
