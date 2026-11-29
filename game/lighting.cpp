#include "game/lighting.h"

#include "game/palette.h"

namespace rpg {

LightingSettings defaultLighting(bool linear) {
    LightingSettings s;
    s.linear = linear;
    // A fairly low sun rakes across the terrain, so neighboring facets differ in brightness.
    s.sunDir = engine::normalize(engine::Vec3{0.55f, 0.6f, 0.45f});
    s.sunColor = engine::toVec3(color(Pal::Cream));
    s.sunIntensity = 0.8f;
    s.skyColor = engine::toVec3(color(Pal::SkyLight));
    s.groundColor = engine::toVec3(color(Pal::LavenderLight));
    s.ambientIntensity = 0.4f;
    s.fogColor = engine::toVec3(color(Pal::Sky));
    return s;
}

void LightingUniforms::lookup(const engine::Shader& shader) {
    linear_ = shader.uniform("uLinearLighting");
    sunDir_ = shader.uniform("uSunDir");
    sunColor_ = shader.uniform("uSunColor");
    sunIntensity_ = shader.uniform("uSunIntensity");
    skyColor_ = shader.uniform("uSkyColor");
    groundColor_ = shader.uniform("uGroundColor");
    ambientIntensity_ = shader.uniform("uAmbientIntensity");
    fogColor_ = shader.uniform("uFogColor");
    fogStart_ = shader.uniform("uFogStart");
    fogEnd_ = shader.uniform("uFogEnd");
    cameraPos_ = shader.uniform("uCameraPos");
    lamps_ = shader.uniform("uLamps[0]");
    lampCount_ = shader.uniform("uLampCount");
    lampColor_ = shader.uniform("uLampColor");
    lampIntensity_ = shader.uniform("uLampIntensity");
}

void LightingUniforms::apply(const LightingSettings& s, engine::Vec3 cameraPos) const {
    engine::setUniform(linear_, s.linear ? 1 : 0);
    engine::setUniform(sunDir_, s.sunDir);
    engine::setUniform(sunColor_, s.sunColor);
    engine::setUniform(sunIntensity_, s.sunIntensity);
    engine::setUniform(skyColor_, s.skyColor);
    engine::setUniform(groundColor_, s.groundColor);
    engine::setUniform(ambientIntensity_, s.ambientIntensity);
    engine::setUniform(fogColor_, s.fogColor);
    engine::setUniform(fogStart_, s.fogStart);
    engine::setUniform(fogEnd_, s.fogEnd);
    engine::setUniform(cameraPos_, cameraPos);
    engine::setUniform(lampIntensity_, s.lampIntensity);
    engine::setUniform(lampCount_, s.lampIntensity > 0.0f ? s.lampCount : 0);
    if (s.lampIntensity > 0.0f && s.lampCount > 0) {
        engine::setUniformArray(lamps_, s.lamps.data(), LightingSettings::kMaxLamps);
        engine::setUniform(lampColor_, s.lampColor);
    }
}

}  // namespace rpg
