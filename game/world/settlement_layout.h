#pragma once

// Internal to the settlement code (settlements.cpp, settlement_layout.cpp): small geometry
// helpers and the layout entry point. Other code uses settlements.h.

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "engine/math/hash.h"
#include "engine/math/scalar.h"
#include "engine/math/vec.h"
#include "game/world/settlements.h"

namespace rpg::settlement {

using engine::Vec2;

// A short local stream of random numbers, seeded by a stateless hash (pure).
struct Dice {
    std::uint32_t state;
    float next() {
        state = engine::hash32(state + 0x9e3779b9U);
        return engine::unitFloat(state);
    }
    float range(float lo, float hi) { return lo + (hi - lo) * next(); }
    int pick(int count) { return std::min(static_cast<int>(next() * static_cast<float>(count)), count - 1); }
    bool chance(float p) { return next() < p; }
};

inline float smoothstep(float edge0, float edge1, float x) {
    const float t = engine::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// rotationY(yaw) on the ground plane: local (x, z) -> world (c*x + s*z, -s*x + c*z).
inline Vec2 rotate(Vec2 local, float yaw) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    return {c * local.x + s * local.y, -s * local.x + c * local.y};
}
inline Vec2 unrotate(Vec2 world, float yaw) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    return {c * world.x - s * world.y, s * world.x + c * world.y};
}
inline Vec2 toWorld(Vec2 center, float yaw, Vec2 local) {
    return center + rotate(local, yaw);
}
inline Vec2 toLocal(Vec2 center, float yaw, Vec2 world) {
    return unrotate(world - center, yaw);
}
// The yaw whose front (local -Z) faces `dir`, and back.
inline float yawFacing(Vec2 dir) {
    return std::atan2(-dir.x, -dir.y);
}
inline Vec2 facingOf(float yaw) {
    return {-std::sin(yaw), -std::cos(yaw)};
}
inline Vec2 direction(float angle) {
    return {std::cos(angle), std::sin(angle)};
}
inline Vec2 perpendicular(Vec2 v) {
    return {-v.y, v.x};
}

// Signed distance from a point to a rectangle (center, half size, yaw): negative inside.
inline float rectDistance(Vec2 p, Vec2 center, Vec2 half, float yaw) {
    const Vec2 l = toLocal(center, yaw, p);
    const float qx = std::fabs(l.x) - half.x, qy = std::fabs(l.y) - half.y;
    const float ox = std::max(qx, 0.0f), oy = std::max(qy, 0.0f);
    return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f);
}

// Signed distance to a patch: its rectangle with the corners cut off by `chamfer`.
inline float patchDistance(const GroundPatch& patch, Vec2 p) {
    const Vec2 l = toLocal(patch.center, patch.yaw, p);
    const float ax = std::fabs(l.x), ay = std::fabs(l.y);
    float d = std::max(ax - patch.halfSize.x, ay - patch.halfSize.y);
    if (patch.chamfer > 0.0f) {
        // The cut: |x| + |y| <= hx + hy - chamfer, as a distance along its normal.
        d = std::max(d, (ax + ay - (patch.halfSize.x + patch.halfSize.y - patch.chamfer)) * 0.70710678f);
    }
    return d;  // exact inside, a little short outside near corners: fine for clearance tests
}

// Distance from a point to a strip's center line, and the strip's half width there.
inline float stripDistance(const GroundStrip& strip, Vec2 p, float* halfWidth = nullptr) {
    const Vec2 ab = strip.b - strip.a;
    const float len2 = engine::dot(ab, ab);
    const float t = len2 > 1e-8f ? engine::clamp(engine::dot(p - strip.a, ab) / len2, 0.0f, 1.0f) : 0.0f;
    if (halfWidth) *halfWidth = engine::lerp(strip.halfWidthA, strip.halfWidthB, t);
    return engine::length(p - (strip.a + ab * t));
}

// Shortest distance from segment ab to a rectangle (0 when they touch or cross).
inline float segmentRectDistance(Vec2 a, Vec2 b, Vec2 center, Vec2 half, float yaw) {
    const Vec2 la = toLocal(center, yaw, a), lb = toLocal(center, yaw, b);
    // Does the segment cross the box? Slab test.
    float t0 = 0.0f, t1 = 1.0f;
    const Vec2 d = lb - la;
    bool hits = true;
    for (int axis = 0; axis < 2 && hits; ++axis) {
        const float o = axis == 0 ? la.x : la.y, dir = axis == 0 ? d.x : d.y, h = axis == 0 ? half.x : half.y;
        if (std::fabs(dir) < 1e-8f) {
            if (o < -h || o > h) hits = false;
        } else {
            float ta = (-h - o) / dir, tb = (h - o) / dir;
            if (ta > tb) std::swap(ta, tb);
            t0 = std::max(t0, ta);
            t1 = std::min(t1, tb);
            if (t0 > t1) hits = false;
        }
    }
    if (hits) return 0.0f;
    const auto boxDistance = [&](Vec2 q) {
        const float ox = std::max(std::fabs(q.x) - half.x, 0.0f), oy = std::max(std::fabs(q.y) - half.y, 0.0f);
        return std::sqrt(ox * ox + oy * oy);
    };
    const auto segmentDistance = [&](Vec2 q) {
        const float len2 = engine::dot(d, d);
        const float t = len2 > 1e-8f ? engine::clamp(engine::dot(q - la, d) / len2, 0.0f, 1.0f) : 0.0f;
        return engine::length(q - (la + d * t));
    };
    float best = std::min(boxDistance(la), boxDistance(lb));
    for (const float sx : {-1.0f, 1.0f}) {
        for (const float sy : {-1.0f, 1.0f}) best = std::min(best, segmentDistance({sx * half.x, sy * half.y}));
    }
    return best;
}

// Whether two rectangles, each grown by `gap` / 2, overlap (separating axis test).
inline bool rectsOverlap(Vec2 ca, Vec2 ha, float yawA, Vec2 cb, Vec2 hb, float yawB, float gap) {
    ha = ha + Vec2{gap * 0.5f, gap * 0.5f};
    hb = hb + Vec2{gap * 0.5f, gap * 0.5f};
    const Vec2 axes[4] = {rotate({1, 0}, yawA), rotate({0, 1}, yawA), rotate({1, 0}, yawB), rotate({0, 1}, yawB)};
    const Vec2 ax = axes[0], az = axes[1], bx = axes[2], bz = axes[3];
    const Vec2 d = cb - ca;
    for (const Vec2 u : axes) {
        const float ra = ha.x * std::fabs(engine::dot(ax, u)) + ha.y * std::fabs(engine::dot(az, u));
        const float rb = hb.x * std::fabs(engine::dot(bx, u)) + hb.y * std::fabs(engine::dot(bz, u));
        if (std::fabs(engine::dot(d, u)) > ra + rb) return false;
    }
    return true;
}

// What the site search found; the layout fills in the rest of the settlement.
struct Site {
    SettlementKind kind = SettlementKind::Village;
    std::uint64_t id = 0;
    Vec2 center;
    float baseHeight = 0.0f;
    Vec2 baseSlope;
    float radius = 0.0f;     // the area that was checked for flat, dry ground
    int count = 0;           // how many buildings to aim for
    Vec2 facing{0.0f, -1.0f};  // huts: toward open land, away from the forest
    std::uint32_t hash = 0;  // seeds the layout
    float maxInfluence = 0.0f;  // the influence must stay within this (the cell margin)
};

// Builds the whole settlement (buildings, paths, props, pads...) on its site. Pure:
// a function of the world seed and the site, sampling only the raw terrain.
void layoutSettlement(std::uint32_t seed, const Site& site, Settlement& out);

}  // namespace rpg::settlement
