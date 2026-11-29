#include "game/world/collision.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "engine/math/scalar.h"

namespace rpg {
namespace {

using engine::Vec2;

constexpr int kIterations = 8;
constexpr float kEpsilon = 1e-6f;

bool pushOutOfCircle(Vec2& p, float radius, Vec2 center, float colliderRadius) {
    const Vec2 d = p - center;
    const float reach = radius + colliderRadius;
    const float dist2 = engine::dot(d, d);
    if (dist2 >= reach * reach) return false;
    const float dist = std::sqrt(dist2);
    p = dist > kEpsilon ? center + d * (reach / dist) : center + Vec2{reach, 0.0f};
    return true;
}

bool pushOutOfBox(Vec2& p, float radius, const Collider& box) {
    // Into the box's frame. rotationY(yaw) maps local (x, z) to world
    // (c*x + s*z, -s*x + c*z), so its transpose maps back.
    const float c = std::cos(box.yaw), s = std::sin(box.yaw);
    const Vec2 d = p - box.center;
    Vec2 local{c * d.x - s * d.y, s * d.x + c * d.y};
    const Vec2 h = box.halfExtents;

    const Vec2 closest{engine::clamp(local.x, -h.x, h.x), engine::clamp(local.y, -h.y, h.y)};
    const Vec2 away = local - closest;
    const float dist2 = engine::dot(away, away);
    if (dist2 >= radius * radius) return false;
    if (dist2 > kEpsilon * kEpsilon) {
        local = closest + away * (radius / std::sqrt(dist2));
    } else if (h.x - std::fabs(local.x) < h.y - std::fabs(local.y)) {
        // The center is inside: leave through the nearest side.
        local.x = (local.x < 0.0f ? -1.0f : 1.0f) * (h.x + radius);
    } else {
        local.y = (local.y < 0.0f ? -1.0f : 1.0f) * (h.y + radius);
    }
    p = box.center + Vec2{c * local.x + s * local.y, -s * local.x + c * local.y};
    return true;
}

}  // namespace

Collider Collider::circle(engine::Vec2 center, float radius) {
    Collider c;
    c.shape = Shape::Circle;
    c.center = center;
    c.radius = radius;
    return c;
}

Collider Collider::box(engine::Vec2 center, engine::Vec2 halfExtents, float yaw) {
    Collider c;
    c.shape = Shape::Box;
    c.center = center;
    c.halfExtents = halfExtents;
    c.yaw = yaw;
    return c;
}

bool pushOut(engine::Vec2& center, float radius, const Collider& collider) {
    return collider.shape == Collider::Shape::Circle ? pushOutOfCircle(center, radius, collider.center, collider.radius)
                                                     : pushOutOfBox(center, radius, collider);
}

float segmentEntry(engine::Vec3 from, engine::Vec3 to, const Collider& collider, float grow) {
    if (collider.shape != Collider::Shape::Box) return 2.0f;
    // Into the box's frame (see pushOutOfBox), then a slab test on both axes.
    const float c = std::cos(collider.yaw), s = std::sin(collider.yaw);
    const auto local = [&](engine::Vec3 p) {
        const engine::Vec2 d{p.x - collider.center.x, p.z - collider.center.y};
        return engine::Vec2{c * d.x - s * d.y, s * d.x + c * d.y};
    };
    const engine::Vec2 a = local(from), b = local(to), d = b - a;
    const engine::Vec2 h = collider.halfExtents + engine::Vec2{grow, grow};
    if (std::fabs(a.x) < h.x && std::fabs(a.y) < h.y) return 2.0f;  // starts inside
    float enter = 0.0f, leave = 1.0f;
    for (int axis = 0; axis < 2; ++axis) {
        const float o = axis == 0 ? a.x : a.y, dir = axis == 0 ? d.x : d.y, half = axis == 0 ? h.x : h.y;
        if (std::fabs(dir) < kEpsilon) {
            if (o < -half || o > half) return 2.0f;
            continue;
        }
        float t0 = (-half - o) / dir, t1 = (half - o) / dir;
        if (t0 > t1) std::swap(t0, t1);
        enter = std::max(enter, t0);
        leave = std::min(leave, t1);
        if (enter > leave) return 2.0f;
    }
    const float y = from.y + (to.y - from.y) * enter;
    if (y < collider.bottom || y > collider.top) return 2.0f;
    return enter;
}

engine::Vec2 resolveCollisions(engine::Vec2 center, float radius, float feetY, float height,
                               std::span<const Collider> colliders) {
    for (int iteration = 0; iteration < kIterations; ++iteration) {
        bool moved = false;
        for (const Collider& collider : colliders) {
            if (feetY >= collider.top || feetY + height <= collider.bottom) continue;
            moved = pushOut(center, radius, collider) || moved;
        }
        if (!moved) break;
    }
    return center;
}

}  // namespace rpg
