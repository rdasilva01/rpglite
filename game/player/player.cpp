#include "game/player/player.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "engine/math/scalar.h"
#include "game/world/terrain.h"

namespace rpg {
namespace {

using engine::Vec3;

constexpr float kStepTolerance = 0.05f;  // tiny rises are always walkable

}  // namespace

float angleDelta(float from, float to) {
    float d = std::fmod(to - from, engine::kTwoPi);
    if (d > engine::kPi) d -= engine::kTwoPi;
    if (d <= -engine::kPi) d += engine::kTwoPi;
    return d;
}

void stepPlayer(PlayerState& s, const PlayerInput& input, float cameraYaw, float dt, const GroundFn& ground,
                const ColliderQuery& colliders, const PlayerTuning& t) {
    // Wanted horizontal velocity, relative to where the camera looks.
    const Vec3 forward{-std::sin(cameraYaw), 0.0f, -std::cos(cameraYaw)};
    const Vec3 right{std::cos(cameraYaw), 0.0f, -std::sin(cameraYaw)};
    Vec3 wish = forward * input.forward + right * input.right;
    if (engine::length(wish) > 1.0f) wish = engine::normalize(wish);
    const Vec3 wanted = wish * (input.sprint ? t.sprintSpeed : t.walkSpeed);

    // Accelerate toward it, limited per tick, so starts and stops ease.
    if (!input.keepVelocity) {
        const float maxChange = (s.onGround ? t.groundAccel : t.airAccel) * dt;
        Vec3 change{wanted.x - s.velocity.x, 0.0f, wanted.z - s.velocity.z};
        const float changeLength = engine::length(change);
        if (changeLength > maxChange) change = change * (maxChange / changeLength);
        s.velocity.x += change.x;
        s.velocity.z += change.z;
    }

    if (input.jump && s.onGround) {
        s.velocity.y = t.jumpSpeed;
        s.onGround = false;
    }

    // Horizontal move. A step is blocked if it climbs steeper than maxSlope or goes into
    // deep water; then try each axis alone, which slides along the obstacle.
    Vec3 p = s.position;
    const auto walkable = [&](float toX, float toZ) {
        const float to = ground(toX, toZ);
        if (to < kSeaLevel - t.maxWadeDepth && to < ground(p.x, p.z)) return false;
        const float distance = std::hypot(toX - p.x, toZ - p.z);
        return to - p.y <= t.maxSlope * distance + kStepTolerance;
    };
    const float dx = s.velocity.x * dt;
    const float dz = s.velocity.z * dt;
    if (walkable(p.x + dx, p.z + dz)) {
        p.x += dx;
        p.z += dz;
    } else if (dx != 0.0f && walkable(p.x + dx, p.z)) {
        p.x += dx;
        s.velocity.z = 0.0f;
    } else if (dz != 0.0f && walkable(p.x, p.z + dz)) {
        p.z += dz;
        s.velocity.x = 0.0f;
    } else {
        s.velocity.x = 0.0f;
        s.velocity.z = 0.0f;
    }

    // Obstacles: push out of them, then drop the velocity into them so the player slides
    // along. If the push would land on ground the player can't walk to, stay put.
    if (colliders) {
        std::vector<Collider> nearby;
        colliders(p.x, p.z, t.radius + engine::length(engine::Vec2{dx, dz}), nearby);
        const engine::Vec2 unpushed{p.x, p.z};
        const engine::Vec2 resolved = resolveCollisions(unpushed, t.radius, p.y, t.height, nearby);
        const engine::Vec2 push = resolved - unpushed;
        if (engine::dot(push, push) > 0.0f) {
            const float to = ground(resolved.x, resolved.y);
            const float distance = std::hypot(resolved.x - s.position.x, resolved.y - s.position.z);
            if (to - s.position.y <= t.maxSlope * distance + kStepTolerance) {
                p.x = resolved.x;
                p.z = resolved.y;
            } else {
                p.x = s.position.x;
                p.z = s.position.z;
            }
            const engine::Vec2 n = engine::normalize(push);
            const float into = s.velocity.x * n.x + s.velocity.z * n.y;
            if (into < 0.0f) {
                s.velocity.x -= n.x * into;
                s.velocity.z -= n.y * into;
            }
        }
    }
    const float moved = std::hypot(p.x - s.position.x, p.z - s.position.z);

    // Vertical. On the ground, follow it down walkable slopes instead of hopping off
    // every bump; walking off a cliff edge starts a fall.
    const float groundHere = ground(p.x, p.z);
    if (s.onGround) {
        if (p.y - groundHere <= t.maxSlope * moved + kStepTolerance) {
            p.y = groundHere;
            s.velocity.y = 0.0f;
        } else {
            s.onGround = false;
        }
    }
    if (!s.onGround) {
        s.velocity.y -= t.gravity * dt;
        p.y += s.velocity.y * dt;
        if (p.y <= groundHere) {
            p.y = groundHere;
            s.velocity.y = 0.0f;
            s.onGround = true;
        }
    }
    s.position = p;

    // Turn the body toward the direction of travel.
    const float speed = std::hypot(s.velocity.x, s.velocity.z);
    if (speed > 0.2f && !input.keepFacing) {
        const float target = std::atan2(-s.velocity.x, -s.velocity.z);
        const float delta = angleDelta(s.facing, target);
        const float maxTurn = t.turnSpeed * dt;
        s.facing += engine::clamp(delta, -maxTurn, maxTurn);
    }

    // Walk cycle: phase advances with distance; amount eases toward how fast we're going.
    const float full = t.fullStrideSpeed > 0.0f ? t.fullStrideSpeed : t.walkSpeed;
    const float targetAmount = s.onGround ? std::min(1.0f, speed / full) : 0.0f;
    s.walkAmount += (targetAmount - s.walkAmount) * std::min(1.0f, 10.0f * dt);
    float stride = t.strideLength;
    if (t.strideLeg > 0.0f) {
        // Eased: the feet are placed by the stride, and starts and stops change the speed a
        // lot each tick. Lengthening quickly (a lagging stride would spin the steps up on
        // starts), shortening over a few ticks (a stop takes the speed away at once).
        float want = strideFor(speed, t.strideLeg);
        if (t.strideCap > 0.0f) want = std::min(want, t.strideCap);
        stride = s.stride + (want - s.stride) * std::min(1.0f, (want > s.stride ? 30.0f : 8.0f) * dt);
    } else if (t.sprintStride > 0.0f && t.sprintSpeed > t.walkSpeed) {
        stride = engine::lerp(t.strideLength, t.sprintStride,
                              engine::clamp((speed - t.walkSpeed) / (t.sprintSpeed - t.walkSpeed), 0.0f, 1.0f));
    }
    s.stride = stride;
    s.walkPhase += speed * dt * engine::kTwoPi / stride;
}

float strideFor(float speed, float legLength) {
    const float leg = std::max(legLength, 0.05f);
    // Strides in leg lengths grow with the speed in units of sqrt(g * leg) (dynamic
    // similarity: Froude-number scaling), up to a run; faster than that the steps quicken
    // more than they lengthen (short legs can't leap that far).
    constexpr float kRun = 2.66f;  // the run's speed in those units (5 m/s for a 0.36 m leg)
    float pace = std::max(speed, 0.0f) / std::sqrt(9.8f * leg);
    if (pace > kRun) pace = kRun + 0.55f * (pace - kRun);
    return leg * (0.556f + 1.564f * pace);
}

PlayerState blendPlayer(const PlayerState& from, const PlayerState& to, float t) {
    PlayerState s = to;
    s.position = engine::lerp(from.position, to.position, t);
    s.facing = from.facing + angleDelta(from.facing, to.facing) * t;
    s.walkPhase = engine::lerp(from.walkPhase, to.walkPhase, t);
    s.walkAmount = engine::lerp(from.walkAmount, to.walkAmount, t);
    s.stride = engine::lerp(from.stride, to.stride, t);
    return s;
}

engine::Vec3 findSpawn(const GroundFn& ground) {
    for (int ring = 0; ring < 400; ++ring) {
        const int samples = ring == 0 ? 1 : 8 * ring;
        for (int k = 0; k < samples; ++k) {
            const float angle = engine::kTwoPi * static_cast<float>(k) / static_cast<float>(samples);
            const float x = static_cast<float>(ring) * 16.0f * std::cos(angle);
            const float z = static_cast<float>(ring) * 16.0f * std::sin(angle);
            const float h = ground(x, z);
            if (h > kSeaLevel + 1.5f) {
                return {x, h, z};
            }
        }
    }
    return {0.0f, std::max(ground(0.0f, 0.0f), kSeaLevel), 0.0f};
}

}  // namespace rpg
