#include "game/world/fly_camera.h"

#include <algorithm>
#include <cmath>

#include "engine/math/scalar.h"
#include "engine/platform/input.h"

namespace rpg {
namespace {

constexpr float kLookRadiansPerPixel = 0.0035f;
constexpr float kSpeed = 16.0f;       // world units per second
constexpr float kFastMultiplier = 5.0f;
constexpr float kMaxPitch = 1.5f;      // just short of straight up/down

}  // namespace

engine::Vec3 FlyCamera::forward() const {
    const float c = std::cos(pitch);
    return {-std::sin(yaw) * c, std::sin(pitch), -std::cos(yaw) * c};
}

engine::Vec3 FlyCamera::right() const {
    return {std::cos(yaw), 0.0f, -std::sin(yaw)};
}

engine::Mat4 FlyCamera::view() const {
    return engine::lookAt(position, position + forward(), {0.0f, 1.0f, 0.0f});
}

void FlyCamera::applyInput(const engine::Input& input, float dt) {
    using engine::Key;
    if (input.mouseDown(engine::MouseButton::Right)) {
        yaw -= input.mouseDeltaX() * kLookRadiansPerPixel;
        pitch = engine::clamp(pitch - input.mouseDeltaY() * kLookRadiansPerPixel, -kMaxPitch, kMaxPitch);
    }

    engine::Vec3 move{};
    if (input.down(Key::W)) move += forward();
    if (input.down(Key::S)) move -= forward();
    if (input.down(Key::D)) move += right();
    if (input.down(Key::A)) move -= right();
    if (input.down(Key::Space)) move.y += 1.0f;
    if (input.down(Key::LCtrl)) move.y -= 1.0f;
    if (engine::length(move) > 0.0f) {
        const float speed = kSpeed * (input.down(Key::LShift) ? kFastMultiplier : 1.0f);
        position += engine::normalize(move) * (speed * dt);
    }
}

FlyCamera FlyCamera::blend(const FlyCamera& from, const FlyCamera& to, float t) {
    FlyCamera c = to;
    c.position = engine::lerp(from.position, to.position, t);
    c.yaw = engine::lerp(from.yaw, to.yaw, t);
    c.pitch = engine::lerp(from.pitch, to.pitch, t);
    return c;
}

}  // namespace rpg
