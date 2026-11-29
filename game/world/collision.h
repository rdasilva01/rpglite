#pragma once

#include <cstdint>
#include <functional>
#include <limits>
#include <span>
#include <vector>

#include "engine/math/vec.h"

namespace rpg {

// A solid obstacle, as a shape on the ground plane (world x, z) extruded vertically from
// `bottom` to `top`. Circles are tree trunks, boulders and stumps; oriented boxes are logs
// and, later, buildings and walls. Collision is resolved in 2D, so things only block
// movement sideways; a low obstacle whose top is under the feet can be jumped over.
struct Collider {
    enum class Shape : std::uint8_t { Circle, Box };

    Shape shape = Shape::Circle;
    engine::Vec2 center;       // world (x, z)
    float radius = 0.0f;       // Circle
    engine::Vec2 halfExtents;  // Box: half size along its own x and z axes
    float yaw = 0.0f;          // Box: rotation about +Y, same convention as engine::rotationY
    float bottom = -std::numeric_limits<float>::infinity();  // world heights
    float top = std::numeric_limits<float>::infinity();
    std::uint64_t propId = 0;  // the prop this belongs to, 0 for none

    static Collider circle(engine::Vec2 center, float radius);
    static Collider box(engine::Vec2 center, engine::Vec2 halfExtents, float yaw);
};

// Pushes a circle (center, radius) out of one collider along the shortest way. Returns
// true and moves `center` if they overlapped.
bool pushOut(engine::Vec2& center, float radius, const Collider& collider);

// Pushes a circle out of every collider that overlaps it vertically (its height span
// [feetY, feetY + height] meets [bottom, top]). Iterates a few times, so a circle wedged
// between two obstacles settles where it touches both. Returns the new center.
engine::Vec2 resolveCollisions(engine::Vec2 center, float radius, float feetY, float height,
                               std::span<const Collider> colliders);

// Where the segment from `from` to `to` first enters a box collider grown by `grow`, as a
// fraction 0..1 of the way; above 1 if it doesn't (or starts inside it, or passes over or
// under its height span). Circles never block it. For keeping cameras out of buildings.
float segmentEntry(engine::Vec3 from, engine::Vec3 to, const Collider& collider, float grow);

// Appends to `out` every collider that may touch a circle of `radius` around (x, z).
// World::collidersNear is the game's; tests pass fixed lists.
using ColliderQuery = std::function<void(float x, float z, float radius, std::vector<Collider>& out)>;

}  // namespace rpg
