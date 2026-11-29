#pragma once

#include <cstdint>
#include <string>

#include "engine/gfx/mesh.h"
#include "engine/gfx/shader.h"
#include "engine/math/mat4.h"
#include "game/env/time_of_day.h"

namespace rpg {

// Draws the sky behind the world in three calls: the dome (gradient, sun, moon) as one
// screen-covering triangle, the stars, and the clouds. It leaves the depth buffer cleared,
// so the world draws over all of it.
class SkyRenderer {
public:
    // shaders/sky.*, stars.*, clouds.*. Keeps the old programs on failure (hot reload).
    bool load(const std::string& shaderDir);
    // The star and cloud meshes for a world seed (sky_field.h).
    void build(std::uint32_t seed);

    struct Frame {
        engine::Mat4 view;       // the world camera's view
        float fovY = 1.0f;       // radians
        float aspect = 1.0f;
        engine::Vec3 eye;
        int pixelWidth = 1, pixelHeight = 1;
        float skyPixel = 3.0f;   // screen pixels per sky pixel
        float time = 0.0f;       // uTime: wraps every 60 s (twinkling)
        double seconds = 0.0;    // TimeOfDay::seconds: the wind on the clouds
        const SkyState* sky = nullptr;
    };
    void draw(const Frame& frame);

    int lastDrawCalls() const { return drawCalls_; }

private:
    engine::Shader dome_, stars_, clouds_;
    struct DomeUniforms {
        GLint right = -1, up = -1, forward = -1, viewport = -1, pixel = -1, zenith = -1, horizon = -1, sunDir = -1,
              sunColor = -1, glow = -1, glowAmount = -1, moonDir = -1, moonColor = -1, moonShade = -1, moonPhase = -1,
              moonAmount = -1;
    } domeU_;
    struct StarUniforms {
        GLint viewProj = -1, spin = -1, viewport = -1, pixel = -1, time = -1, amount = -1;
    } starU_;
    struct CloudUniforms {
        GLint viewProj = -1, camera = -1, drift = -1, tile = -1, cover = -1, lightDir = -1, light = -1, lit = -1,
              shade = -1, horizon = -1, haze = -1;
    } cloudU_;
    engine::Mesh triangle_, starMesh_, cloudMesh_;
    std::uint32_t builtSeed_ = 0;
    bool built_ = false;
    int drawCalls_ = 0;
};

}  // namespace rpg
