#include <doctest/doctest.h>

#include <cmath>
#include <vector>

#include "engine/math/scalar.h"
#include "game/world/collision.h"

using namespace rpg;
using engine::Vec2;

namespace {

// Distance from a point to a box collider's outline (0 inside).
float distanceToBox(Vec2 p, const Collider& box) {
    const float c = std::cos(box.yaw), s = std::sin(box.yaw);
    const Vec2 d = p - box.center;
    const Vec2 local{c * d.x - s * d.y, s * d.x + c * d.y};
    const float ox = std::max(std::fabs(local.x) - box.halfExtents.x, 0.0f);
    const float oz = std::max(std::fabs(local.y) - box.halfExtents.y, 0.0f);
    return std::hypot(ox, oz);
}

}  // namespace

TEST_CASE("collision: a circle pushes out of a circle along the line between centers") {
    const Collider trunk = Collider::circle({1, 2}, 0.4f);
    Vec2 p{1.5f, 2.0f};
    CHECK(pushOut(p, 0.3f, trunk));
    CHECK(p.x == doctest::Approx(1.7f));
    CHECK(p.y == doctest::Approx(2.0f));

    Vec2 clear{2.0f, 2.0f};
    CHECK_FALSE(pushOut(clear, 0.3f, trunk));
    CHECK(clear.x == 2.0f);

    Vec2 dead{1, 2};  // exactly on the center: still gets out
    CHECK(pushOut(dead, 0.3f, trunk));
    CHECK(engine::length(dead - trunk.center) == doctest::Approx(0.7f));
}

TEST_CASE("collision: a rotated box pushes a circle out perpendicular to the side it touches") {
    // A 4 x 1 box turned 30 degrees.
    const Collider wall = Collider::box({2, 3}, {2.0f, 0.5f}, engine::radians(30.0f));
    // rotationY(yaw) maps the box's local +Z to world (sin, cos): the long side's normal.
    const Vec2 normal{std::sin(wall.yaw), std::cos(wall.yaw)};
    Vec2 p = wall.center + normal * 0.6f;  // 0.1 m from the long side, radius 0.3: overlapping
    const Vec2 before = p;
    CHECK(pushOut(p, 0.3f, wall));
    CHECK(distanceToBox(p, wall) == doctest::Approx(0.3f));
    const Vec2 moved = p - before;
    CHECK(moved.x == doctest::Approx(normal.x * 0.2f));
    CHECK(moved.y == doctest::Approx(normal.y * 0.2f));

    // A corner pushes diagonally.
    const Vec2 axisX{std::cos(wall.yaw), -std::sin(wall.yaw)};  // the box's local +X in the world
    Vec2 corner = wall.center + axisX * 2.1f + normal * 0.6f;
    CHECK(pushOut(corner, 0.3f, wall));
    CHECK(distanceToBox(corner, wall) == doctest::Approx(0.3f));

    // A center inside the box leaves through the nearest side.
    Vec2 inside = wall.center + normal * 0.3f;
    CHECK(pushOut(inside, 0.3f, wall));
    CHECK(distanceToBox(inside, wall) == doctest::Approx(0.3f));
    CHECK(engine::dot(inside - wall.center, normal) > 0.5f);
}

TEST_CASE("collision: resolve settles between two obstacles and skips ones below the feet") {
    const std::vector<Collider> trunks = {Collider::circle({-0.5f, 0}, 0.3f), Collider::circle({0.5f, 0}, 0.3f)};
    const Vec2 p = resolveCollisions({0.0f, 0.1f}, 0.3f, 0.0f, 1.5f, trunks);
    for (const Collider& c : trunks) {
        CHECK(engine::length(p - c.center) >= 0.6f - 1e-3f);
    }

    Collider log = Collider::box({0, 0}, {1.0f, 0.3f}, 0.0f);
    log.bottom = -1.0f;
    log.top = 0.5f;
    const Collider logs[] = {log};
    const Vec2 jumping = resolveCollisions({0.0f, 0.2f}, 0.3f, 0.8f, 1.5f, logs);  // feet above the top
    CHECK(jumping.y == 0.2f);
    const Vec2 walking = resolveCollisions({0.0f, 0.2f}, 0.3f, 0.0f, 1.5f, logs);
    CHECK(walking.y == doctest::Approx(0.6f));
}
