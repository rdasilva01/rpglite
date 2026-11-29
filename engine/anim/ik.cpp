#include "engine/anim/ik.h"

#include <algorithm>
#include <cmath>

namespace engine {

Mat4 basis(Vec3 x, Vec3 y, Vec3 z) {
    Mat4 m;
    m.at(0, 0) = x.x, m.at(1, 0) = x.y, m.at(2, 0) = x.z;
    m.at(0, 1) = y.x, m.at(1, 1) = y.y, m.at(2, 1) = y.z;
    m.at(0, 2) = z.x, m.at(1, 2) = z.y, m.at(2, 2) = z.z;
    return m;
}

Mat4 transposedRotation(const Mat4& m) {
    Mat4 t;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) t.at(r, c) = m.at(c, r);
    }
    return t;
}

Vec3 eulerFromRotation(const Mat4& r) {
    // r = Rz * Ry * Rx: r20 = -sin y, r21 = cos y sin x, r22 = cos y cos x,
    // r10 = sin z cos y, r00 = cos z cos y.
    const float sy = std::clamp(-r.at(2, 0), -1.0f, 1.0f);
    const float y = std::asin(sy);
    if (std::fabs(sy) > 0.99999f) {
        // Gimbal lock: only x - z (or x + z) is known; put it all on z.
        return {0.0f, y, std::atan2(-r.at(0, 1), r.at(1, 1))};
    }
    return {std::atan2(r.at(2, 1), r.at(2, 2)), y, std::atan2(r.at(1, 0), r.at(0, 0))};
}

Mat4 slerpRotation(const Mat4& from, const Mat4& to, float t) {
    Mat4 a = from;
    a.at(0, 3) = a.at(1, 3) = a.at(2, 3) = 0.0f;
    const Mat4 d = transposedRotation(from) * to;  // from -> to, in from's frame
    const float cosAngle = std::clamp((d.at(0, 0) + d.at(1, 1) + d.at(2, 2) - 1.0f) * 0.5f, -1.0f, 1.0f);
    const float angle = std::acos(cosAngle);
    if (angle < 1e-5f) return a;
    Vec3 axis{d.at(2, 1) - d.at(1, 2), d.at(0, 2) - d.at(2, 0), d.at(1, 0) - d.at(0, 1)};
    if (length(axis) < 1e-4f) {
        // A half turn: the axis from the diagonal (d = 2 a a^T - I), signed by the largest.
        const Vec3 diag{d.at(0, 0), d.at(1, 1), d.at(2, 2)};
        axis = {std::sqrt(std::max(0.0f, (diag.x + 1.0f) * 0.5f)), std::sqrt(std::max(0.0f, (diag.y + 1.0f) * 0.5f)),
                std::sqrt(std::max(0.0f, (diag.z + 1.0f) * 0.5f))};
        if (axis.x >= axis.y && axis.x >= axis.z) {
            axis.y = std::copysign(axis.y, d.at(0, 1));
            axis.z = std::copysign(axis.z, d.at(0, 2));
        } else if (axis.y >= axis.z) {
            axis.x = std::copysign(axis.x, d.at(0, 1));
            axis.z = std::copysign(axis.z, d.at(1, 2));
        } else {
            axis.x = std::copysign(axis.x, d.at(0, 2));
            axis.y = std::copysign(axis.y, d.at(1, 2));
        }
    }
    return a * rotationAxis(axis, angle * t);
}

TwoBoneIk solveTwoBone(Vec3 root, Vec3 target, float upperLength, float lowerLength, Vec3 pole, bool bendsForward,
                       float maxReach) {
    TwoBoneIk out;
    const float a = std::max(upperLength, 1e-5f), b = std::max(lowerLength, 1e-5f);
    Vec3 toTarget = target - root;
    float d = length(toTarget);
    const Vec3 dir = d > 1e-6f ? toTarget / d : Vec3{0.0f, -1.0f, 0.0f};
    const float longest = (a + b) * std::clamp(maxReach, 0.0f, 1.0f);
    const float shortest = std::fabs(a - b) + 1e-4f;
    const float wanted = d;
    // Near full extension the joint's angle changes ever faster with the distance (it
    // would snap straight): from 98% of the reach on, the limb eases into it instead.
    const float soft = 0.98f * longest;
    if (d > soft && longest > shortest) d = soft + (longest - soft) * (1.0f - std::exp(-(d - soft) / (longest - soft)));
    d = std::clamp(d, shortest, std::max(longest, shortest));
    out.reached = std::fabs(wanted - d) < 1e-4f;

    // The pole, made perpendicular to the root-to-target line: the plane the limb bends in.
    Vec3 side = pole - dir * dot(pole, dir);
    if (length(side) < 1e-5f) {
        // The pole is along the limb: fall back to any perpendicular.
        side = cross(dir, std::fabs(dir.x) < 0.9f ? Vec3{1.0f, 0.0f, 0.0f} : Vec3{0.0f, 0.0f, 1.0f});
    }
    side = normalize(side);

    // The angle at the root between the target line and the upper bone (law of cosines).
    const float cosRoot = std::clamp((a * a + d * d - b * b) / (2.0f * a * d), -1.0f, 1.0f);
    const float sinRoot = std::sqrt(std::max(0.0f, 1.0f - cosRoot * cosRoot));
    const Vec3 upperDir = dir * cosRoot + side * sinRoot;
    out.joint = root + upperDir * a;
    out.end = root + dir * d;
    const Vec3 lowerDir = normalize(out.end - out.joint);

    // The upper bone's frame: -Y along the bone, Z toward (elbows) or away from (knees)
    // the joint's pole, so the lower bone bends about X.
    const Vec3 y = -upperDir;
    Vec3 z = side - y * dot(side, y);
    z = length(z) > 1e-5f ? normalize(z) : Vec3{0.0f, 0.0f, 1.0f};
    if (!bendsForward) z = -z;
    const Vec3 x = cross(y, z);
    out.upper = eulerFromRotation(basis(x, y, z));

    // The bend between the bones, about the upper bone's X.
    const float bend = std::acos(std::clamp(dot(upperDir, lowerDir), -1.0f, 1.0f));
    out.lower = {bendsForward ? bend : -bend, 0.0f, 0.0f};
    return out;
}

}  // namespace engine
