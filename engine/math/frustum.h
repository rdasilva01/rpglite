#pragma once

#include <array>
#include <cmath>

#include "engine/math/mat4.h"
#include "engine/math/vec.h"

namespace engine {

// The six planes of a camera's view volume, for culling whole objects before drawing.
struct Frustum {
    struct Plane {
        Vec3 normal;  // points into the frustum
        float d = 0.0f;
    };
    std::array<Plane, 6> planes;

    // Gribb-Hartmann: the planes are sums and differences of the clip matrix rows.
    static Frustum fromViewProj(const Mat4& m) {
        Frustum f;
        const auto row = [&](int r) { return Vec4{m.at(r, 0), m.at(r, 1), m.at(r, 2), m.at(r, 3)}; };
        const Vec4 r0 = row(0), r1 = row(1), r2 = row(2), r3 = row(3);
        const Vec4 sums[6] = {
            {r3.x + r0.x, r3.y + r0.y, r3.z + r0.z, r3.w + r0.w},  // left
            {r3.x - r0.x, r3.y - r0.y, r3.z - r0.z, r3.w - r0.w},  // right
            {r3.x + r1.x, r3.y + r1.y, r3.z + r1.z, r3.w + r1.w},  // bottom
            {r3.x - r1.x, r3.y - r1.y, r3.z - r1.z, r3.w - r1.w},  // top
            {r3.x + r2.x, r3.y + r2.y, r3.z + r2.z, r3.w + r2.w},  // near
            {r3.x - r2.x, r3.y - r2.y, r3.z - r2.z, r3.w - r2.w},  // far
        };
        for (int i = 0; i < 6; ++i) {
            const Vec3 n{sums[i].x, sums[i].y, sums[i].z};
            const float len = length(n);
            f.planes[static_cast<std::size_t>(i)] = {n / len, sums[i].w / len};
        }
        return f;
    }

    // False only when the box is entirely outside one plane. Boxes near a corner can
    // pass while invisible; that's fine for culling.
    bool intersectsBox(Vec3 boxMin, Vec3 boxMax) const {
        for (const Plane& p : planes) {
            const Vec3 farthest{p.normal.x >= 0 ? boxMax.x : boxMin.x, p.normal.y >= 0 ? boxMax.y : boxMin.y,
                                p.normal.z >= 0 ? boxMax.z : boxMin.z};
            if (dot(p.normal, farthest) + p.d < 0.0f) {
                return false;
            }
        }
        return true;
    }
};

}  // namespace engine
