#include "game/render/world_renderer.h"

#include <algorithm>
#include <cmath>

#include "engine/gfx/gl.h"
#include "engine/math/scalar.h"
#include "game/palette.h"
#include "game/world/world.h"

namespace rpg {
namespace {

using engine::Mat4;
using engine::Vec3;
using engine::Vec4;

constexpr float kTerrainTileSize = 2.0f;       // world units per texture repeat (16 px/m)
constexpr float kPropShadowOpacity = 0.16f;    // blob shadows under trees and rocks
constexpr float kNearPlane = 0.1f;

Vec3 pal(Pal entry) {
    return engine::toVec3(color(entry));
}

}  // namespace

bool WorldRenderer::load(const std::string& dir) {
    bool ok = lit_.loadFiles(dir + "/lit.vert", dir + "/lit.frag");
    ok = unlit_.loadFiles(dir + "/unlit.vert", dir + "/unlit.frag") && ok;
    ok = terrain_.loadFiles(dir + "/terrain.vert", dir + "/terrain.frag") && ok;
    ok = characters_.load(dir) && ok;
    ok = fx_.load(dir + "/fx.vert", dir + "/fx.frag") && ok;
    ok = sky_.load(dir) && ok;
    if (!lit_.valid() || !unlit_.valid() || !terrain_.valid()) return false;
    litU_ = {lit_.uniform("uViewProj"),   lit_.uniform("uModel"),      lit_.uniform("uTextures"),
             lit_.uniform("uTime"),       lit_.uniform("uSink"),       lit_.uniform("uPushers[0]"),
             lit_.uniform("uCameraFade"), lit_.uniform("uFocus"),      lit_.uniform("uDitherPixel"),
             lit_.uniform("uGlowLayers"), lit_.uniform("uNightGlow"),  lit_.uniform("uGlowColor"),
             lit_.uniform("uFlash"),      lit_.uniform("uFlashColor"), lit_.uniform("uGhost")};
    unlitU_ = {unlit_.uniform("uViewProj"), unlit_.uniform("uModel"), unlit_.uniform("uTextures"),
               unlit_.uniform("uOpacity"),  unlit_.uniform("uFade"),  unlit_.uniform("uCameraPos")};
    terrainU_ = {terrain_.uniform("uViewProj"), terrain_.uniform("uTextures"), terrain_.uniform("uTileSize"),
                 terrain_.uniform("uWaterLayer"), terrain_.uniform("uTime"), terrain_.uniform("uFoamColor"),
                 terrain_.uniform("uWetColor"),   terrain_.uniform("uSparkle")};
    litLighting_.lookup(lit_);
    terrainLighting_.lookup(terrain_);
    return ok;
}

void WorldRenderer::setLayers(int water, std::array<int, 4> glowing) {
    waterLayer_ = water;
    glowLayers_ = glowing;
}

void WorldRenderer::begin(Frame& f) {
    f.viewProj = engine::perspective(f.fovY, f.aspect, kNearPlane, f.farPlane) * f.view;
    f.frustum = engine::Frustum::fromViewProj(f.viewProj);
    f.camRight = {f.view.at(0, 0), f.view.at(0, 1), f.view.at(0, 2)};
    f.camUp = {f.view.at(1, 0), f.view.at(1, 1), f.view.at(1, 2)};

    const Vec3 fog = f.lighting.fogColor;
    gl::ClearColor(fog.x, fog.y, fog.z, 1.0f);
    gl::Clear(gl::COLOR_BUFFER_BIT | gl::DEPTH_BUFFER_BIT);

    SkyRenderer::Frame sky;
    sky.view = f.view;
    sky.fovY = f.fovY;
    sky.aspect = f.aspect;
    sky.eye = f.eye;
    sky.pixelWidth = f.pixelWidth;
    sky.pixelHeight = f.pixelHeight;
    sky.skyPixel = std::max(2.0f, std::round(static_cast<float>(f.pixelHeight) / 300.0f));
    sky.time = f.time;
    sky.seconds = f.seconds;
    sky.sky = f.sky;
    sky_.draw(sky);

    gl::Enable(gl::DEPTH_TEST);
    gl::DepthMask(1);
    gl::Enable(gl::CULL_FACE);
}

void WorldRenderer::drawWorld(World& world, const Frame& f) {
    if (textures_) textures_->bind(0);

    // Terrain and its water.
    terrain_.bind();
    engine::setUniform(terrainU_.textures, 0);
    engine::setUniform(terrainU_.viewProj, f.viewProj);
    engine::setUniform(terrainU_.tileSize, kTerrainTileSize);
    engine::setUniform(terrainU_.waterLayer, static_cast<float>(waterLayer_));
    engine::setUniform(terrainU_.time, f.time);
    engine::setUniform(terrainU_.foamColor, pal(Pal::Cream));
    engine::setUniform(terrainU_.wetColor, pal(Pal::Umber));
    if (f.sky) {
        // Glints follow whichever light is up: cream sun by day, pale blue moon at night.
        const SkyState& s = *f.sky;
        const Vec3 glint = engine::lerp(pal(Pal::Cream), pal(Pal::SkyLight), s.night);
        const float strength = engine::clamp(s.lightIntensity / 0.8f, 0.0f, 1.0f) * (0.6f + 0.3f * s.daylight) *
                               (1.0f - 0.85f * s.rain);
        engine::setUniform(terrainU_.sparkle, Vec4{glint.x, glint.y, glint.z, strength});
    } else {
        engine::setUniform(terrainU_.sparkle, Vec4{});
    }
    terrainLighting_.apply(f.lighting, f.eye);
    world.drawTerrain(f.frustum);
    // Settlement paths and plazas, painted over the terrain.
    gl::Enable(gl::POLYGON_OFFSET_FILL);
    gl::PolygonOffset(-1.0f, -2.0f);
    world.drawGroundPaint(f.frustum);
    gl::Disable(gl::POLYGON_OFFSET_FILL);

    // Blob shadows under trees and rocks: blended onto the terrain, pulled toward the
    // camera a little so they never z-fight with it.
    unlit_.bind();
    engine::setUniform(unlitU_.viewProj, f.viewProj);
    engine::setUniform(unlitU_.model, Mat4{});
    engine::setUniform(unlitU_.opacity, kPropShadowOpacity);
    engine::setUniform(unlitU_.fade, engine::Vec2{f.lighting.fogStart, f.lighting.fogEnd});  // match the fog
    engine::setUniform(unlitU_.cameraPos, f.eye);
    gl::Enable(gl::BLEND);
    gl::BlendFunc(gl::SRC_ALPHA, gl::ONE_MINUS_SRC_ALPHA);
    gl::DepthMask(0);
    gl::Enable(gl::POLYGON_OFFSET_FILL);
    gl::PolygonOffset(-1.0f, -4.0f);
    world.drawShadows(f.frustum);
    gl::Disable(gl::POLYGON_OFFSET_FILL);
    gl::DepthMask(1);
    gl::Disable(gl::BLEND);

    // Props are already in world space; foliage sways with uTime and bends around pushers.
    bindWorldLit(f);
    world.drawProps(f.frustum);
    engine::setUniform(litU_.sink, Vec3{World::kDetailFadeStart, World::kDetailDistance, World::kDetailSinkDepth});
    world.drawDetails(f.frustum, f.eye);
    engine::setUniform(litU_.sink, Vec3{});
}

void WorldRenderer::bindWorldLit(const Frame& f) {
    lit_.bind();
    if (textures_) textures_->bind(0);
    engine::setUniform(litU_.textures, 0);
    engine::setUniform(litU_.viewProj, f.viewProj);
    engine::setUniform(litU_.model, Mat4{});
    engine::setUniform(litU_.time, f.time);
    engine::setUniform(litU_.sink, Vec3{});
    engine::setUniform(litU_.flash, 0.0f);
    engine::setUniform(litU_.ghost, 0.0f);
    engine::setUniformArray(litU_.pushers, f.pushers.data(), kMaxPushers);
    engine::setUniform(litU_.cameraFade, Vec4{f.fade.nearGone, f.fade.nearClear, f.fade.occluderRadius, f.fade.occluderFade});
    engine::setUniform(litU_.focus, f.focus ? Vec4{f.focus->x, f.focus->y, f.focus->z, 1.0f} : Vec4{});
    engine::setUniform(litU_.ditherPixel, std::max(1.0f, std::round(static_cast<float>(f.pixelHeight) / 450.0f)));
    engine::setUniform(litU_.glowLayers, Vec4{static_cast<float>(glowLayers_[0]), static_cast<float>(glowLayers_[1]),
                                              static_cast<float>(glowLayers_[2]), static_cast<float>(glowLayers_[3])});
    engine::setUniform(litU_.nightGlow, f.sky ? f.sky->night : 0.0f);
    engine::setUniform(litU_.glowColor, pal(Pal::Butter));
    litLighting_.apply(f.lighting, f.eye);
}

void WorldRenderer::drawLit(const Frame& f, const std::function<void(GLint)>& draw) {
    bindWorldLit(f);
    draw(litU_.model);
    engine::setUniform(litU_.model, Mat4{});
}

void WorldRenderer::drawGhost(const Frame& f, Pal tint, const std::function<void(GLint)>& draw) {
    bindWorldLit(f);
    engine::setUniform(litU_.flash, 0.55f);
    engine::setUniform(litU_.flashColor, pal(tint));
    engine::setUniform(litU_.ghost, 0.4f);
    draw(litU_.model);
    engine::setUniform(litU_.model, Mat4{});
    engine::setUniform(litU_.flash, 0.0f);
    engine::setUniform(litU_.ghost, 0.0f);
}

void WorldRenderer::drawCharacters(std::span<const CharacterInstance> list, const Frame& f, float outlineWidth) {
    CharacterRenderer::Frame frame;
    frame.viewProj = f.viewProj;
    frame.eye = f.eye;
    frame.lighting = &f.lighting;
    frame.textures = textures_;
    frame.outlineWidth = outlineWidth;
    frame.shadowFade = {f.lighting.fogStart, f.lighting.fogEnd};
    characters_.draw(list, frame);
}

void WorldRenderer::drawEffects(const engine::FxBatch& batch, const Frame& f) {
    engine::FxRenderer::Frame frame;
    frame.viewProj = f.viewProj;
    frame.eye = f.eye;
    frame.fogColor = f.lighting.fogColor;
    frame.fogStart = f.lighting.fogStart;
    frame.fogEnd = f.lighting.fogEnd;
    fx_.draw(batch, frame);
}

GLint WorldRenderer::bindPlainLit(const Mat4& viewProj, const LightingSettings& lighting, Vec3 eye) {
    lit_.bind();
    if (textures_) textures_->bind(0);
    engine::setUniform(litU_.textures, 0);
    engine::setUniform(litU_.viewProj, viewProj);
    engine::setUniform(litU_.model, Mat4{});
    engine::setUniform(litU_.time, 0.0f);
    engine::setUniform(litU_.sink, Vec3{});
    engine::setUniform(litU_.flash, 0.0f);
    engine::setUniform(litU_.ghost, 0.0f);
    const std::array<Vec4, kMaxPushers> none{};
    engine::setUniformArray(litU_.pushers, none.data(), kMaxPushers);
    engine::setUniform(litU_.cameraFade, Vec4{});
    engine::setUniform(litU_.focus, Vec4{});
    engine::setUniform(litU_.nightGlow, 0.0f);
    engine::setUniform(litU_.glowLayers, Vec4{-1.0f, -1.0f, -1.0f, -1.0f});
    litLighting_.apply(lighting, eye);
    return litU_.model;
}

GLint WorldRenderer::bindUnlit2D(const Mat4& projection) {
    unlit_.bind();
    engine::setUniform(unlitU_.textures, 0);
    engine::setUniform(unlitU_.model, Mat4{});
    engine::setUniform(unlitU_.opacity, 1.0f);
    engine::setUniform(unlitU_.fade, engine::Vec2{});
    engine::setUniform(unlitU_.viewProj, projection);
    return unlitU_.model;
}

}  // namespace rpg
