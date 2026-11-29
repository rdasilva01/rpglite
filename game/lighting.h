#pragma once

#include <array>

#include "engine/gfx/shader.h"
#include "engine/math/vec.h"

namespace rpg {

// Values for the uniforms in shaders/common/lighting.glsl. Colors are sRGB palette values.
// In the World view they come from the time of day (lightingFor in game/env/time_of_day.h).
struct LightingSettings {
    static constexpr int kMaxLamps = 12;  // lighting.glsl's kMaxLamps

    bool linear = true;
    engine::Vec3 sunDir{0.0f, 1.0f, 0.0f};  // toward the key light: the sun, or the moon
    engine::Vec3 sunColor;
    float sunIntensity = 0.6f;
    engine::Vec3 skyColor;
    engine::Vec3 groundColor;
    float ambientIntensity = 0.55f;
    engine::Vec3 fogColor;
    float fogStart = 1e6f;
    float fogEnd = 2e6f;
    // Warm point lights (settlement lamps after dark): xyz the light, w its reach; the first
    // lampCount are lit.
    std::array<engine::Vec4, kMaxLamps> lamps{};
    int lampCount = 0;
    engine::Vec3 lampColor;
    float lampIntensity = 0.0f;  // 0: no lamps
};

// The look of the views without a time of day (showcase, lineups): warm sun, cool
// lavender-ish ambient so shadows stay pastel, and fog in the sky color. It's the day's
// mid-morning keyframe.
LightingSettings defaultLighting(bool linear);

// Uniform locations of the shared lighting block, for one shader program.
class LightingUniforms {
public:
    void lookup(const engine::Shader& shader);
    void apply(const LightingSettings& settings, engine::Vec3 cameraPos) const;

private:
    GLint linear_ = -1, sunDir_ = -1, sunColor_ = -1, sunIntensity_ = -1;
    GLint skyColor_ = -1, groundColor_ = -1, ambientIntensity_ = -1;
    GLint fogColor_ = -1, fogStart_ = -1, fogEnd_ = -1, cameraPos_ = -1;
    GLint lamps_ = -1, lampCount_ = -1, lampColor_ = -1, lampIntensity_ = -1;
};

}  // namespace rpg
