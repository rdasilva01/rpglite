#include "game/render/sky_renderer.h"

#include <cmath>
#include <cstddef>
#include <vector>

#include "engine/gfx/gl.h"
#include "engine/gfx/mesh_data.h"
#include "engine/math/scalar.h"
#include "game/env/sky_field.h"
#include "game/palette.h"

namespace rpg {
namespace {

using engine::Mat4;
using engine::Vec2;
using engine::Vec3;
using engine::Vec4;

struct StarVertex {
    Vec3 direction;
    Vec2 corner;
    engine::Rgba8 color;
    Vec4 params;  // brightness, size, twinkles per minute, phase
};
constexpr engine::VertexAttrib kStarAttribs[] = {
    {0, 3, gl::FLOAT, false, offsetof(StarVertex, direction)},
    {1, 2, gl::FLOAT, false, offsetof(StarVertex, corner)},
    {2, 4, gl::UNSIGNED_BYTE, true, offsetof(StarVertex, color)},
    {3, 4, gl::FLOAT, false, offsetof(StarVertex, params)},
};
const engine::VertexLayout kStarLayout{static_cast<GLsizei>(sizeof(StarVertex)), kStarAttribs};

struct CloudVertex {
    Vec3 offset;
    Vec3 normal;
    Vec3 center;  // x, z in the tile; y altitude
    float rank;
};
constexpr engine::VertexAttrib kCloudAttribs[] = {
    {0, 3, gl::FLOAT, false, offsetof(CloudVertex, offset)},
    {1, 3, gl::FLOAT, false, offsetof(CloudVertex, normal)},
    {2, 3, gl::FLOAT, false, offsetof(CloudVertex, center)},
    {3, 1, gl::FLOAT, false, offsetof(CloudVertex, rank)},
};
const engine::VertexLayout kCloudLayout{static_cast<GLsizei>(sizeof(CloudVertex)), kCloudAttribs};

constexpr float kCloudBase = -4.0f;  // puffs are cut flat this far below a cloud's center
constexpr float kHazeStart = 260.0f;
constexpr float kHazeEnd = 700.0f;   // fully hazed before a cloud wraps (half a tile away)
constexpr float kCloudFar = 1400.0f;

Vec3 pal(Pal entry) {
    return engine::toVec3(color(entry));
}

}  // namespace

bool SkyRenderer::load(const std::string& dir) {
    bool ok = dome_.loadFiles(dir + "/sky.vert", dir + "/sky.frag");
    ok = stars_.loadFiles(dir + "/stars.vert", dir + "/stars.frag") && ok;
    ok = clouds_.loadFiles(dir + "/clouds.vert", dir + "/clouds.frag") && ok;
    if (!dome_.valid() || !stars_.valid() || !clouds_.valid()) return false;
    domeU_ = {dome_.uniform("uRight"),     dome_.uniform("uUp"),         dome_.uniform("uForward"),
              dome_.uniform("uViewport"),  dome_.uniform("uPixel"),      dome_.uniform("uZenith"),
              dome_.uniform("uHorizon"),   dome_.uniform("uSunDir"),     dome_.uniform("uSunColor"),
              dome_.uniform("uGlow"),      dome_.uniform("uGlowAmount"), dome_.uniform("uMoonDir"),
              dome_.uniform("uMoonColor"), dome_.uniform("uMoonShade"),  dome_.uniform("uMoonPhase"),
              dome_.uniform("uMoonAmount")};
    starU_ = {stars_.uniform("uViewProj"), stars_.uniform("uSpin"), stars_.uniform("uViewport"),
              stars_.uniform("uPixel"),    stars_.uniform("uTime"), stars_.uniform("uAmount")};
    cloudU_ = {clouds_.uniform("uViewProj"), clouds_.uniform("uCamera"),   clouds_.uniform("uDrift"),
               clouds_.uniform("uTile"),     clouds_.uniform("uCover"),    clouds_.uniform("uLightDir"),
               clouds_.uniform("uLight"),    clouds_.uniform("uLit"),      clouds_.uniform("uShade"),
               clouds_.uniform("uHorizon"),  clouds_.uniform("uHaze")};
    if (triangle_.empty()) {
        engine::MeshData tri;
        tri.addTriangle({-1.0f, -1.0f, 0.0f}, {3.0f, -1.0f, 0.0f}, {-1.0f, 3.0f, 0.0f}, engine::Surface{});
        triangle_.upload(tri);
    }
    return ok;
}

void SkyRenderer::build(std::uint32_t seed) {
    if (built_ && seed == builtSeed_) return;
    built_ = true;
    builtSeed_ = seed;

    // Stars: a square of four corners each.
    std::vector<StarVertex> stars;
    std::vector<std::uint32_t> starIndices;
    for (const Star& s : starField(seed)) {
        const auto first = static_cast<std::uint32_t>(stars.size());
        const Vec4 params{s.brightness, s.size, static_cast<float>(s.twinkle), s.phase};
        for (const Vec2 corner : {Vec2{-1, -1}, Vec2{1, -1}, Vec2{1, 1}, Vec2{-1, 1}}) {
            stars.push_back({s.direction, corner, engine::toRgba8(s.color), params});
        }
        for (const std::uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) starIndices.push_back(first + i);
    }
    starMesh_.upload(stars.data(), stars.size(), kStarLayout, starIndices);

    // Clouds: faceted puffs, cut flat underneath, each vertex knowing its cloud.
    std::vector<CloudVertex> clouds;
    std::vector<std::uint32_t> cloudIndices;
    for (const Cloud& c : cloudField(seed)) {
        engine::MeshData mesh;
        std::uint32_t puffSeed = c.seed;
        for (const CloudPuff& puff : c.puffs) {
            mesh.addIcosphere(puff.offset, puff.radii, engine::Surface{}, 1, 0.1f, puffSeed++);
        }
        const Vec3 center{c.center.x, c.altitude, c.center.y};
        for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
            Vec3 p[3];
            for (int k = 0; k < 3; ++k) {
                p[k] = mesh.vertices[mesh.indices[i + static_cast<std::size_t>(k)]].position;
                p[k].y = std::max(p[k].y, kCloudBase);
            }
            const Vec3 n = engine::cross(p[1] - p[0], p[2] - p[0]);
            if (engine::length(n) < 1e-4f) continue;  // flattened to nothing
            const Vec3 normal = engine::normalize(n);
            const auto first = static_cast<std::uint32_t>(clouds.size());
            for (const Vec3& q : p) clouds.push_back({q, normal, center, c.rank});
            for (const std::uint32_t k : {0u, 1u, 2u}) cloudIndices.push_back(first + k);
        }
    }
    cloudMesh_.upload(clouds.data(), clouds.size(), kCloudLayout, cloudIndices);
}

void SkyRenderer::draw(const Frame& f) {
    drawCalls_ = 0;
    if (!f.sky) return;
    const SkyState& sky = *f.sky;
    const Vec2 viewport{static_cast<float>(f.pixelWidth), static_cast<float>(f.pixelHeight)};
    const Vec3 right{f.view.at(0, 0), f.view.at(0, 1), f.view.at(0, 2)};
    const Vec3 up{f.view.at(1, 0), f.view.at(1, 1), f.view.at(1, 2)};
    const Vec3 forward{-f.view.at(2, 0), -f.view.at(2, 1), -f.view.at(2, 2)};
    const float tanY = std::tan(0.5f * f.fovY);

    gl::Disable(gl::DEPTH_TEST);
    gl::DepthMask(0);
    gl::Disable(gl::CULL_FACE);

    // The dome.
    dome_.bind();
    engine::setUniform(domeU_.right, right * (tanY * f.aspect));
    engine::setUniform(domeU_.up, up * tanY);
    engine::setUniform(domeU_.forward, forward);
    engine::setUniform(domeU_.viewport, viewport);
    engine::setUniform(domeU_.pixel, f.skyPixel);
    engine::setUniform(domeU_.zenith, sky.zenith);
    engine::setUniform(domeU_.horizon, sky.horizon);
    engine::setUniform(domeU_.sunDir, sky.sunDir);
    engine::setUniform(domeU_.sunColor, sky.sunColor);
    engine::setUniform(domeU_.glow, sky.glow);
    // The halo is strongest with the sun low, and fades under rain.
    const float low = 1.0f - engine::clamp(sky.sunDir.y / 0.45f, 0.0f, 1.0f);
    engine::setUniform(domeU_.glowAmount, (0.35f + 0.65f * low) * (1.0f - 0.8f * sky.rain));
    engine::setUniform(domeU_.moonDir, sky.moonDir);
    engine::setUniform(domeU_.moonColor, sky.moonColor);
    engine::setUniform(domeU_.moonShade, pal(Pal::Lavender));
    engine::setUniform(domeU_.moonPhase, static_cast<float>(sky.moonPhase));
    engine::setUniform(domeU_.moonAmount, engine::clamp(sky.stars * 1.2f, 0.0f, 1.0f) * (1.0f - 0.7f * sky.rain));
    triangle_.draw();
    ++drawCalls_;

    gl::Enable(gl::BLEND);
    gl::BlendFunc(gl::SRC_ALPHA, gl::ONE_MINUS_SRC_ALPHA);
    if (sky.stars > 0.01f && !starMesh_.empty()) {
        Mat4 rotation = f.view;
        rotation.at(0, 3) = rotation.at(1, 3) = rotation.at(2, 3) = 0.0f;
        const Mat4 proj = engine::perspective(f.fovY, f.aspect, 0.1f, 10.0f);
        const float spin = engine::kTwoPi * sky.hour / 24.0f;
        stars_.bind();
        engine::setUniform(starU_.viewProj, proj * rotation);
        engine::setUniform(starU_.spin, engine::rotationAxis(starPole(), spin));
        engine::setUniform(starU_.viewport, viewport);
        engine::setUniform(starU_.pixel, f.skyPixel);
        engine::setUniform(starU_.time, f.time);
        engine::setUniform(starU_.amount, sky.stars);
        starMesh_.draw();
        ++drawCalls_;
    }
    gl::Disable(gl::BLEND);

    // Clouds: their own far plane (they float past the world's), depth-tested among
    // themselves, then the depth is cleared for the world.
    gl::Enable(gl::DEPTH_TEST);
    gl::DepthMask(1);
    gl::Enable(gl::CULL_FACE);
    if (!cloudMesh_.empty()) {
        clouds_.bind();
        engine::setUniform(cloudU_.viewProj, engine::perspective(f.fovY, f.aspect, 1.0f, kCloudFar) * f.view);
        engine::setUniform(cloudU_.camera, f.eye);
        engine::setUniform(cloudU_.drift, cloudDrift(f.seconds));
        engine::setUniform(cloudU_.tile, kCloudTile);
        engine::setUniform(cloudU_.cover, sky.clouds);
        engine::setUniform(cloudU_.lightDir, sky.lightDir);
        engine::setUniform(cloudU_.light, engine::clamp(sky.lightIntensity / 0.8f, 0.0f, 1.0f));
        engine::setUniform(cloudU_.lit, sky.cloudLit);
        engine::setUniform(cloudU_.shade, sky.cloudShade);
        engine::setUniform(cloudU_.horizon, sky.horizon);
        engine::setUniform(cloudU_.haze, Vec2{kHazeStart, kHazeEnd});
        cloudMesh_.draw();
        ++drawCalls_;
    }
    gl::Clear(gl::DEPTH_BUFFER_BIT);
}

}  // namespace rpg
