#pragma once

// A tiny software renderer for looking at creature bodies without a window: shaded or flat
// triangles with a depth buffer and an ink edge, and a skeleton drawn as bones with their
// section rings. Only the picture tests use it (they are skipped unless asked for).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#include "engine/anim/rig.h"
#include "engine/gfx/image.h"
#include "engine/gfx/skinned_mesh.h"
#include "engine/math/vec.h"
#include "game/creatures/skeleton.h"

namespace pictures {

using engine::Rgba8;
using engine::Vec3;

struct Canvas {
    engine::Image image;
    std::vector<float> depth;
    Canvas(int width, int height, Rgba8 paper) {
        image.width = width, image.height = height;
        image.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), paper);
        depth.assign(image.pixels.size(), -std::numeric_limits<float>::infinity());
    }
    void set(int x, int y, Rgba8 c) {
        if (x >= 0 && y >= 0 && x < image.width && y < image.height) image.pixels[static_cast<std::size_t>(y * image.width + x)] = c;
    }
};

// An orthographic view into a square of the canvas: the model turned `yaw` about its up
// axis (-90: seen from its right side, nose to the right; -180: from the front) and tipped
// `pitch` toward the viewer, fitted to bounds.
struct View {
    float yaw = -1.5708f, pitch = 0.0f;
    int left = 0, top = 0, size = 256;
    float scale = 100.0f;
    Vec3 middle;
    Vec3 turn(Vec3 p) const {
        const float c = std::cos(yaw), s = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
        const Vec3 a{p.x * c + p.z * s, p.y, -p.x * s + p.z * c};
        return {a.x, a.y * cp - a.z * sp, a.y * sp + a.z * cp};
    }
    Vec3 project(Vec3 p) const {
        const Vec3 v = turn(p) - middle;
        return {static_cast<float>(left) + 0.5f * static_cast<float>(size) + v.x * scale,
                static_cast<float>(top) + 0.5f * static_cast<float>(size) - v.y * scale, v.z};
    }
    void fit(Vec3 lo, Vec3 hi, float fill = 0.86f) {
        Vec3 a{1e9f, 1e9f, 1e9f}, b{-1e9f, -1e9f, -1e9f};
        for (int i = 0; i < 8; ++i) {
            const Vec3 v = turn({i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z});
            a = {std::min(a.x, v.x), std::min(a.y, v.y), std::min(a.z, v.z)};
            b = {std::max(b.x, v.x), std::max(b.y, v.y), std::max(b.z, v.z)};
        }
        middle = (a + b) * 0.5f;
        scale = fill * static_cast<float>(size) / std::max({b.x - a.x, b.y - a.y, 0.01f});
    }
};

// A mesh moved from its rest pose to a pose, as the shader would (the picture tests look at
// animation this way).
inline engine::SkinnedMeshData posed(const engine::SkinnedMeshData& mesh, const engine::Rig& rig, const engine::Pose& pose) {
    std::vector<engine::Mat4> frames(rig.size()), skin(rig.size());
    engine::boneTransforms(rig, pose, frames);
    engine::skinMatrices(rig, frames, skin);
    engine::SkinnedMeshData out = mesh;
    for (engine::SkinnedVertex& v : out.vertices) {
        const engine::Mat4 m = engine::vertexSkin(v, skin);
        v.position = engine::transformPoint(m, v.position);
        v.normal = normalize(engine::skinNormal(m, v.normal));
    }
    return out;
}

// Fills a mesh's triangles: lit by a fixed light in its vertex colors, or flat in `flat`.
inline void fill(Canvas& canvas, const View& view, const engine::SkinnedMeshData& mesh, const Rgba8* flat = nullptr) {
    const Vec3 light = normalize(Vec3{-0.35f, 0.75f, 0.55f});
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const engine::SkinnedVertex* v[3];
        Vec3 p[3], n[3];
        for (int k = 0; k < 3; ++k) {
            v[k] = &mesh.vertices[mesh.indices[i + static_cast<std::size_t>(k)]];
            p[k] = view.project(v[k]->position);
            n[k] = view.turn(v[k]->normal);
        }
        const float area = (p[1].x - p[0].x) * (p[2].y - p[0].y) - (p[2].x - p[0].x) * (p[1].y - p[0].y);
        if (std::fabs(area) < 1e-7f) continue;
        const int x0 = std::max(view.left, static_cast<int>(std::floor(std::min({p[0].x, p[1].x, p[2].x}))));
        const int x1 = std::min(view.left + view.size - 1, static_cast<int>(std::ceil(std::max({p[0].x, p[1].x, p[2].x}))));
        const int y0 = std::max(view.top, static_cast<int>(std::floor(std::min({p[0].y, p[1].y, p[2].y}))));
        const int y1 = std::min(view.top + view.size - 1, static_cast<int>(std::ceil(std::max({p[0].y, p[1].y, p[2].y}))));
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                if (x < 0 || y < 0 || x >= canvas.image.width || y >= canvas.image.height) continue;
                const float fx = static_cast<float>(x) + 0.5f, fy = static_cast<float>(y) + 0.5f;
                const float w0 = ((p[1].x - fx) * (p[2].y - fy) - (p[2].x - fx) * (p[1].y - fy)) / area;
                const float w1 = ((p[2].x - fx) * (p[0].y - fy) - (p[0].x - fx) * (p[2].y - fy)) / area;
                const float w2 = 1.0f - w0 - w1;
                if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;
                const float z = w0 * p[0].z + w1 * p[1].z + w2 * p[2].z;
                const auto at = static_cast<std::size_t>(y * canvas.image.width + x);
                if (z <= canvas.depth[at]) continue;
                canvas.depth[at] = z;
                if (flat) {
                    canvas.image.pixels[at] = *flat;
                    continue;
                }
                const Vec3 normal = normalize(n[0] * w0 + n[1] * w1 + n[2] * w2);
                const float lit = 0.5f + 0.5f * std::max(0.0f, dot(normal, light));
                const float shade = lit > 0.78f ? 1.0f : lit > 0.6f ? 0.9f : 0.78f;  // three flat tones
                const auto tone = [&](std::uint8_t a, std::uint8_t b, std::uint8_t c) {
                    return static_cast<std::uint8_t>(std::clamp((w0 * static_cast<float>(a) + w1 * static_cast<float>(b) + w2 * static_cast<float>(c)) * shade, 0.0f, 255.0f));
                };
                canvas.image.pixels[at] = {tone(v[0]->color.r, v[1]->color.r, v[2]->color.r), tone(v[0]->color.g, v[1]->color.g, v[2]->color.g),
                                           tone(v[0]->color.b, v[1]->color.b, v[2]->color.b), 255};
            }
        }
    }
}

// Inks the outline of what's been filled in a view's square, and creases where the depth jumps.
inline void ink(Canvas& canvas, const View& view, float jump = 0.035f) {
    const int w = canvas.image.width;
    std::vector<std::size_t> edge;
    const float none = -std::numeric_limits<float>::infinity();
    for (int y = std::max(view.top, 1); y < std::min(view.top + view.size, canvas.image.height - 1); ++y) {
        for (int x = std::max(view.left, 1); x < std::min(view.left + view.size, w - 1); ++x) {
            const auto at = static_cast<std::size_t>(y * w + x);
            const float d = canvas.depth[at];
            if (d == none) continue;
            for (const std::size_t o : {at - 1, at + 1, at - static_cast<std::size_t>(w), at + static_cast<std::size_t>(w)}) {
                if (canvas.depth[o] == none || d - canvas.depth[o] > jump) {
                    edge.push_back(at);
                    break;
                }
            }
        }
    }
    for (const std::size_t at : edge) canvas.image.pixels[at] = {24, 22, 28, 255};
}

inline void line(Canvas& canvas, float x0, float y0, float x1, float y1, Rgba8 color, int thick = 2) {
    const int steps = std::max(1, static_cast<int>(std::max(std::fabs(x1 - x0), std::fabs(y1 - y0)) * 1.5f));
    for (int i = 0; i <= steps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        const int x = static_cast<int>(x0 + (x1 - x0) * t), y = static_cast<int>(y0 + (y1 - y0) * t);
        for (int dy = 0; dy < thick; ++dy) {
            for (int dx = 0; dx < thick; ++dx) canvas.set(x + dx - thick / 2, y + dy - thick / 2, color);
        }
    }
}
inline void line(Canvas& canvas, const View& view, Vec3 a, Vec3 b, Rgba8 color, int thick = 2) {
    const Vec3 pa = view.project(a), pb = view.project(b);
    line(canvas, pa.x, pa.y, pb.x, pb.y, color, thick);
}

// A skeleton's chains: each bone a line, each joint a dot with its section as a ring. Both sides of paired chains.
inline void bones(Canvas& canvas, const View& view, const rpg::Skeleton& skeleton) {
    static constexpr Rgba8 kColors[] = {{60, 90, 170, 255}, {190, 90, 60, 255}, {70, 140, 90, 255}, {150, 90, 170, 255}, {170, 140, 50, 255}};
    for (std::size_t c = 0; c < skeleton.chains.size(); ++c) {
        const rpg::SkinChain& chain = skeleton.chains[c];
        const Rgba8 color = kColors[std::min(c, std::size_t{4})];
        for (int side = 0; side < (chain.paired ? 2 : 1); ++side) {
            const auto flip = [&](Vec3 p) { return side == 1 ? Vec3{-p.x, p.y, p.z} : p; };
            for (std::size_t j = 0; j < chain.joints.size(); ++j) {
                const Vec3 at = chain.joints[j].at;
                const Vec3 next = j + 1 < chain.joints.size() ? chain.joints[j + 1].at : at;
                const Vec3 prev = j > 0 ? chain.joints[j - 1].at : at;
                Vec3 axis = normalize(next - prev);
                if (dot(axis, axis) < 0.5f) axis = {0.0f, 0.0f, -1.0f};
                Vec3 across = normalize(chain.side - axis * dot(chain.side, axis));
                const Vec3 up = cross(across, axis);
                if (j + 1 < chain.joints.size()) line(canvas, view, flip(at), flip(next), color, 3);
                Vec3 last;
                for (int k = 0; k <= 32; ++k) {
                    const float a = static_cast<float>(k) * 6.2831853f / 32.0f;
                    const Vec3 p = at + across * (std::cos(a) * chain.joints[j].w) + up * (std::sin(a) * chain.joints[j].h);
                    if (k > 0) line(canvas, view, flip(last), flip(p), color, 1);
                    last = p;
                }
                const Vec3 dot2 = view.project(flip(at));
                for (int dy = -3; dy <= 3; ++dy) {
                    for (int dx = -3; dx <= 3; ++dx) {
                        if (dx * dx + dy * dy <= 10) canvas.set(static_cast<int>(dot2.x) + dx, static_cast<int>(dot2.y) + dy, {24, 22, 28, 255});
                    }
                }
            }
        }
    }
}

}  // namespace pictures
