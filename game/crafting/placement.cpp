#include "game/crafting/placement.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "engine/math/scalar.h"

namespace rpg {
namespace {

using engine::Vec2;
using engine::Vec3;

constexpr float kGap = 0.35f;  // between the player's body and the station's front

}  // namespace

std::string_view placeBlockText(PlaceBlock block) {
    switch (block) {
        case PlaceBlock::None: return "";
        case PlaceBlock::Steep: return "Too steep here";
        case PlaceBlock::Water: return "Not in the water";
        case PlaceBlock::Blocked: return "Something's in the way";
    }
    return "";
}

PropInstance Placement::prop() const {
    PropInstance p;
    p.kind = stationProp(station);
    p.position = position;
    p.yaw = yaw;
    return p;
}

Placement placeStation(Station station, Vec3 feet, float facing, float turn, const SurfaceFn& surface,
                       const ColliderQuery& colliders) {
    Placement out;
    out.station = station;
    out.yaw = facing + engine::kPi + turn;  // its front (-Z) faces the player
    // Its footprint from its collider: half sizes along its own x and z.
    PropInstance probe;
    probe.kind = stationProp(station);
    probe.yaw = out.yaw;
    const std::optional<Collider> shape = propCollider(probe);
    Vec2 half{0.4f, 0.4f};
    if (shape) half = shape->shape == Collider::Shape::Box ? shape->halfExtents : Vec2{shape->radius, shape->radius};
    // A step in front of the player: far enough that its nearest edge clears them, whichever
    // way it's turned.
    const float c = std::cos(out.yaw), s = std::sin(out.yaw);
    const Vec2 forward{-std::sin(facing), -std::cos(facing)};
    const float depth = std::fabs(engine::dot(forward, Vec2{c, -s})) * half.x + std::fabs(engine::dot(forward, Vec2{s, c})) * half.y;
    const Vec2 center = Vec2{feet.x, feet.z} + forward * (0.3f + kGap + depth);
    const auto local = [&](float lx, float lz) { return center + Vec2{c * lx + s * lz, -s * lx + c * lz}; };

    // The ground under its middle and corners.
    const SurfacePoint middle = surface(center.x, center.y);
    float lowest = middle.height, highest = middle.height;
    bool wet = middle.height < kSeaLevel + 0.05f;
    bool steep = middle.normal.y < kPlaceSteepness;
    for (const float sx : {-1.0f, 1.0f}) {
        for (const float sz : {-1.0f, 1.0f}) {
            const Vec2 p = local(sx * half.x, sz * half.y);
            const SurfacePoint g = surface(p.x, p.y);
            lowest = std::min(lowest, g.height);
            highest = std::max(highest, g.height);
            wet = wet || g.height < kSeaLevel + 0.05f;
            steep = steep || g.normal.y < kPlaceSteepness;
        }
    }
    out.position = {center.x, lowest - 0.03f, center.y};
    if (wet) {
        out.block = PlaceBlock::Water;
        return out;
    }
    if (steep || highest - lowest > kPlaceMaxStep || std::fabs(middle.height - feet.y) > 1.2f) {
        out.block = PlaceBlock::Steep;
        return out;
    }
    // Something in the way: circles along its long side cover the footprint.
    if (colliders) {
        std::vector<Collider> near;
        colliders(center.x, center.y, std::max(half.x, half.y) + 0.5f, near);
        const bool alongX = half.x >= half.y;
        const float r = std::min(half.x, half.y) + 0.05f;
        const float length = std::max(half.x, half.y) - std::min(half.x, half.y);
        const int n = 1 + static_cast<int>(std::ceil(length / std::max(r, 0.1f)));
        for (const Collider& other : near) {
            if (other.top < lowest + 0.05f || other.bottom > highest + 1.0f) continue;  // under or over it
            for (int k = 0; k < n; ++k) {
                const float t = n > 1 ? -length + 2.0f * length * static_cast<float>(k) / static_cast<float>(n - 1) : 0.0f;
                Vec2 p = alongX ? local(t, 0.0f) : local(0.0f, t);
                if (pushOut(p, r, other)) {
                    out.block = PlaceBlock::Blocked;
                    return out;
                }
            }
        }
    }
    return out;
}

}  // namespace rpg
