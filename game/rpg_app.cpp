#include "game/rpg_app.h"

#include <algorithm>
#include <cmath>

#include "engine/core/log.h"
#include "engine/gfx/gl.h"
#include "engine/math/mat4.h"
#include "engine/math/scalar.h"
#include "engine/platform/input.h"
#include "engine/platform/window.h"
#include "game/palette.h"

namespace rpg {
namespace {

using engine::Mat4;
using engine::Vec3;

constexpr float kOrbitRadiansPerSecond = 0.15f;
constexpr const char* kMaterialsPath = RPGLITE_ASSET_DIR "/data/materials.txt";

const char* viewName(View view) {
    switch (view) {
        case View::Scene: return "Scene";
        case View::Materials: return "Materials";
        case View::Patterns: return "Patterns";
    }
    return "";
}

Vec3 paletteVec(Pal entry) {
    return engine::toVec3(color(entry));
}

}  // namespace

bool RpgApp::init(engine::AppContext&) {
    if (!loadShaders() || !loadMaterials()) {
        return false;
    }
    buildScene();
    engine::logInfo("Tab: next view | F5: reload shaders + materials | F2: lighting | Space: pause orbit");
    return true;
}

bool RpgApp::loadShaders() {
    const bool litOk = litShader_.loadFiles(RPGLITE_ASSET_DIR "/shaders/lit.vert", RPGLITE_ASSET_DIR "/shaders/lit.frag");
    const bool unlitOk =
        unlitShader_.loadFiles(RPGLITE_ASSET_DIR "/shaders/unlit.vert", RPGLITE_ASSET_DIR "/shaders/unlit.frag");
    if (!litShader_.valid() || !unlitShader_.valid()) {
        return false;
    }
    lit_.viewProj = litShader_.uniform("uViewProj");
    lit_.model = litShader_.uniform("uModel");
    lit_.textures = litShader_.uniform("uTextures");
    lit_.linearLighting = litShader_.uniform("uLinearLighting");
    lit_.sunDir = litShader_.uniform("uSunDir");
    lit_.sunColor = litShader_.uniform("uSunColor");
    lit_.sunIntensity = litShader_.uniform("uSunIntensity");
    lit_.skyColor = litShader_.uniform("uSkyColor");
    lit_.groundColor = litShader_.uniform("uGroundColor");
    lit_.ambientIntensity = litShader_.uniform("uAmbientIntensity");
    unlit_.viewProj = unlitShader_.uniform("uViewProj");
    unlit_.textures = unlitShader_.uniform("uTextures");
    return litOk && unlitOk;
}

bool RpgApp::loadMaterials() {
    if (!materials_.load(kMaterialsPath)) {
        return materials_.textures().layers() > 0;  // keep going on the previous materials
    }
    galleryDirty_ = true;
    return true;
}

// Every material on a cube, in a ring around a small cobble platform.
void RpgApp::buildScene() {
    const auto surfaceFor = [&](const char* name, Pal fallback) {
        const int layer = materials_.layerOf(name);
        return layer >= 0 ? engine::texturedSurface(layer) : engine::flatSurface(engine::toRgba8(color(fallback)));
    };

    engine::MeshData mesh;
    mesh.addQuad({-15, 0, 15}, {15, 0, 15}, {15, 0, -15}, {-15, 0, -15}, surfaceFor("grass", Pal::Grass));
    mesh.addBox({0, 0.05f, 0}, {1.5f, 0.05f, 1.5f}, surfaceFor("cobble", Pal::Stone));
    mesh.addBox({0, 0.6f, 0}, {0.5f, 0.5f, 0.5f}, surfaceFor("crate", Pal::Bark));

    const auto& recipes = materials_.library().materials;
    const auto count = static_cast<float>(recipes.size());
    const float radius = std::max(3.5f, count * 1.7f / engine::kTwoPi);
    for (std::size_t i = 0; i < recipes.size(); ++i) {
        const float angle = engine::kTwoPi * static_cast<float>(i) / count;
        const Vec3 center{radius * std::cos(angle), 0.5f, radius * std::sin(angle)};
        mesh.addBox(center, {0.5f, 0.5f, 0.5f}, engine::texturedSurface(static_cast<int>(i)));
    }
    scene_.upload(mesh);
}

void RpgApp::tick(engine::AppContext& ctx) {
    const engine::Input& input = ctx.input;
    if (input.pressed(engine::Key::Escape)) {
        ctx.quitRequested = true;
    }
    if (input.pressed(engine::Key::F5)) {
        reloadRequested_ = true;
    }
    if (input.pressed(engine::Key::F2)) {
        linearLighting_ = !linearLighting_;
        engine::logInfo("lighting: %s", linearLighting_ ? "linear" : "sRGB/gamma");
    }
    if (input.pressed(engine::Key::Tab)) {
        view_ = view_ == View::Scene ? View::Materials : view_ == View::Materials ? View::Patterns : View::Scene;
    }
    if (input.pressed(engine::Key::Space)) {
        orbitPaused_ = !orbitPaused_;
    }

    prevOrbitAngle_ = orbitAngle_;
    if (!orbitPaused_) {
        orbitAngle_ += kOrbitRadiansPerSecond * static_cast<float>(ctx.tickSeconds);
    }
    if (orbitAngle_ > engine::kTwoPi) {  // wrap both so the blend stays continuous
        orbitAngle_ -= engine::kTwoPi;
        prevOrbitAngle_ -= engine::kTwoPi;
    }
}

void RpgApp::render(engine::AppContext& ctx, float alpha) {
    if (reloadRequested_) {
        reloadRequested_ = false;
        const bool shadersOk = loadShaders();
        const bool materialsOk = materials_.load(kMaterialsPath);
        if (materialsOk) {
            galleryDirty_ = true;
            buildScene();
        }
        engine::logInfo("reload: shaders %s, materials %s", shadersOk ? "ok" : "FAILED", materialsOk ? "ok" : "FAILED");
    }

    if (view_ == View::Scene) {
        renderScene(ctx, alpha);
    } else {
        renderGallery(ctx);
    }
}

void RpgApp::renderScene(engine::AppContext& ctx, float alpha) {
    ctx.status = "Scene  (Tab: next view, Space: pause orbit)";

    const Vec3 sky = paletteVec(Pal::Sky);
    gl::ClearColor(sky.x, sky.y, sky.z, 1.0f);
    gl::Clear(gl::COLOR_BUFFER_BIT | gl::DEPTH_BUFFER_BIT);
    gl::Enable(gl::DEPTH_TEST);
    gl::Enable(gl::CULL_FACE);

    const int width = ctx.window.pixelWidth();
    const int height = ctx.window.pixelHeight();
    const float aspect = height > 0 ? static_cast<float>(width) / static_cast<float>(height) : 1.0f;
    const float orbit = engine::lerp(prevOrbitAngle_, orbitAngle_, alpha);
    const Vec3 eye{9.0f * std::cos(orbit), 4.5f, 9.0f * std::sin(orbit)};
    const Mat4 viewProj = engine::perspective(engine::radians(55.0f), aspect, 0.1f, 500.0f) *
                          engine::lookAt(eye, {0.0f, 0.4f, 0.0f}, {0.0f, 1.0f, 0.0f});

    litShader_.bind();
    materials_.textures().bind(0);
    engine::setUniform(lit_.textures, 0);
    engine::setUniform(lit_.viewProj, viewProj);
    engine::setUniform(lit_.model, Mat4{});
    engine::setUniform(lit_.linearLighting, linearLighting_ ? 1 : 0);
    engine::setUniform(lit_.sunDir, engine::normalize(Vec3{0.45f, 0.85f, 0.3f}));
    engine::setUniform(lit_.sunColor, paletteVec(Pal::Cream));
    engine::setUniform(lit_.sunIntensity, 0.6f);
    // Cool, light ambient keeps shadows pastel (lavender-ish) instead of muddy brown.
    engine::setUniform(lit_.skyColor, paletteVec(Pal::SkyLight));
    engine::setUniform(lit_.groundColor, paletteVec(Pal::LavenderLight));
    engine::setUniform(lit_.ambientIntensity, 0.55f);
    scene_.draw();
}

void RpgApp::renderGallery(engine::AppContext& ctx) {
    const int width = ctx.window.pixelWidth();
    const int height = ctx.window.pixelHeight();
    if (galleryDirty_ || galleryView_ != view_ || galleryWidth_ != width || galleryHeight_ != height) {
        gallery_.build(view_ == View::Materials ? GalleryPage::Materials : GalleryPage::Patterns, materials_, width,
                       height);
        galleryDirty_ = false;
        galleryView_ = view_;
        galleryWidth_ = width;
        galleryHeight_ = height;
    }

    const float density = ctx.window.pixelDensity();
    const std::string* label = gallery_.labelAt(ctx.input.mouseX() * density, ctx.input.mouseY() * density);
    ctx.status = label ? *label : std::string(viewName(view_)) + "  (Tab: next view, hover a tile for its recipe)";

    const Vec3 background = paletteVec(Pal::Cream);
    gl::ClearColor(background.x, background.y, background.z, 1.0f);
    gl::Clear(gl::COLOR_BUFFER_BIT | gl::DEPTH_BUFFER_BIT);
    gl::Disable(gl::DEPTH_TEST);
    gl::Disable(gl::CULL_FACE);

    unlitShader_.bind();
    (view_ == View::Materials ? materials_.textures() : materials_.previews()).bind(0);
    engine::setUniform(unlit_.textures, 0);
    engine::setUniform(unlit_.viewProj, engine::orthographic(0.0f, static_cast<float>(width),
                                                             static_cast<float>(height), 0.0f, -1.0f, 1.0f));
    gallery_.draw();
}

}  // namespace rpg
