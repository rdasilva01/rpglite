#include "game/render/camera_fade.h"

#include <algorithm>
#include <array>

#include "engine/math/scalar.h"

namespace rpg {
namespace {

float smoothstep(float edge0, float edge1, float x) {
    const float t = engine::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

constexpr std::array<int, 16> kBayer = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};

}  // namespace

float bayer4(int x, int y) {
    const int cx = ((x % 4) + 4) % 4, cy = ((y % 4) + 4) % 4;
    return (static_cast<float>(kBayer[static_cast<std::size_t>(cy * 4 + cx)]) + 0.5f) / 16.0f;
}

float cameraFade(engine::Vec3 p, engine::Vec3 eye, std::optional<engine::Vec3> focus, const CameraFadeSettings& s) {
    float fade = 1.0f - smoothstep(s.nearGone, s.nearClear, engine::length(p - eye));
    if (focus) {
        engine::Vec3 axis = *focus - eye;
        const float len = engine::length(axis);
        if (len > 1e-3f) {
            axis = axis / len;
            const float along = engine::dot(p - eye, axis);
            if (along > 0.0f && along < len - 0.45f) {
                const float r = engine::length(p - (eye + axis * along));
                float k = 1.0f - smoothstep(s.occluderRadius * 0.55f, s.occluderRadius, r);
                k *= 1.0f - smoothstep(len - 1.1f, len - 0.45f, along);
                fade = std::max(fade, k * s.occluderFade);
            }
        }
    }
    return fade;
}

}  // namespace rpg
