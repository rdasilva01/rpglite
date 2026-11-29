#include "game/player/follow_camera.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "engine/math/scalar.h"
#include "engine/platform/input.h"
#include "game/world/terrain.h"

namespace rpg {
namespace {

constexpr float kLookRadiansPerPixel = 0.005f;
constexpr float kMinPitch = -1.3f;  // looking down steeply
constexpr float kMaxPitch = 0.5f;   // looking up a little
constexpr float kMinDistance = 2.5f;
constexpr float kMaxDistance = 18.0f;
constexpr float kZoomPerWheelStep = 0.88f;
constexpr float kClearance = 0.5f;  // minimum eye height above ground or water
constexpr float kWallClearance = 0.35f;  // the eye stays this far in front of walls
constexpr float kMinWallDistance = 0.8f;  // but no closer to the target than this

}  // namespace

void FollowCamera::applyInput(const engine::Input& input, bool look, bool zoom, float sensitivity, bool invertY) {
    if (look) {
        const float turn = kLookRadiansPerPixel * sensitivity;
        yaw -= input.mouseDeltaX() * turn;
        pitch = engine::clamp(pitch - input.mouseDeltaY() * turn * (invertY ? -1.0f : 1.0f), kMinPitch, kMaxPitch);
    }
    if (zoom && input.wheel() != 0.0f) {
        distance = engine::clamp(distance * std::pow(kZoomPerWheelStep, input.wheel()), kMinDistance, kMaxDistance);
    }
}

engine::Vec3 FollowCamera::forward() const {
    const float c = std::cos(pitch);
    return {-std::sin(yaw) * c, std::sin(pitch), -std::cos(yaw) * c};
}

engine::Vec3 FollowCamera::eye(engine::Vec3 target, const GroundFn& ground, const ColliderQuery& obstacles) const {
    engine::Vec3 e = target - forward() * distance;
    if (obstacles && distance <= kMaxDistance) {  // beyond the zoom range: an overview (--camera), left alone
        std::vector<Collider> near;
        const engine::Vec3 mid = (target + e) * 0.5f;
        obstacles(mid.x, mid.z, 0.5f * distance + kWallClearance, near);
        float t = 1.0f;
        for (const Collider& c : near) t = std::min(t, segmentEntry(target, e, c, kWallClearance));
        if (t < 1.0f) e = target + (e - target) * std::max(t, kMinWallDistance / std::max(distance, 1e-3f));
    }
    e.y = std::max(e.y, std::max(ground(e.x, e.z), kSeaLevel) + kClearance);
    return e;
}

FollowCamera FollowCamera::blend(const FollowCamera& from, const FollowCamera& to, float t) {
    FollowCamera c;
    c.yaw = engine::lerp(from.yaw, to.yaw, t);
    c.pitch = engine::lerp(from.pitch, to.pitch, t);
    c.distance = engine::lerp(from.distance, to.distance, t);
    return c;
}

}  // namespace rpg
