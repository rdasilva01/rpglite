#include "game/rpg_app.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "engine/core/log.h"
#include "engine/gfx/gl.h"
#include "engine/math/frustum.h"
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
constexpr std::uint64_t kChunkBudgetNs = 4'000'000;  // terrain generation per frame
constexpr float kTerrainTileSize = 2.0f;               // world units per texture repeat (16 px/m)
constexpr const char* kMaterialsPath = RPGLITE_ASSET_DIR "/data/materials.txt";
#define RPGLITE_SHADER(name) RPGLITE_ASSET_DIR "/shaders/" name

const char* viewName(View view) {
    switch (view) {
        case View::World: return "World";
        case View::Showcase: return "Showcase";
        case View::Materials: return "Materials";
        case View::Patterns: return "Patterns";
    }
    return "";
}

View nextView(View view) {
    switch (view) {
        case View::World: return View::Showcase;
        case View::Showcase: return View::Materials;
        case View::Materials: return View::Patterns;
        case View::Patterns: return View::World;
    }
    return View::World;
}

Vec3 paletteVec(Pal entry) {
    return engine::toVec3(color(entry));
}

void clearTo(Pal entry) {
    const Vec3 c = paletteVec(entry);
    gl::ClearColor(c.x, c.y, c.z, 1.0f);
    gl::Clear(gl::COLOR_BUFFER_BIT | gl::DEPTH_BUFFER_BIT);
}

}  // namespace

bool RpgApp::init(engine::AppContext&) {
    if (!loadShaders() || !loadMaterials()) {
        return false;
    }
    buildShowcase();
    world_.reset(seed_, terrainLayers());

    camera_.position = {0.0f, std::max(terrainHeight(seed_, 0.0f, 0.0f), kSeaLevel) + 12.0f, 0.0f};
    camera_.pitch = -0.2f;
    prevCamera_ = camera_;
    world_.preload(camera_.position);

    engine::logInfo("world seed %u | Tab: next view | F5: reload shaders + materials | F2: lighting", seed_);
    return true;
}

bool RpgApp::loadShaders() {
    bool ok = litShader_.loadFiles(RPGLITE_SHADER("lit.vert"), RPGLITE_SHADER("lit.frag"));
    ok = unlitShader_.loadFiles(RPGLITE_SHADER("unlit.vert"), RPGLITE_SHADER("unlit.frag")) && ok;
    ok = terrainShader_.loadFiles(RPGLITE_SHADER("terrain.vert"), RPGLITE_SHADER("terrain.frag")) && ok;
    if (!litShader_.valid() || !unlitShader_.valid() || !terrainShader_.valid()) {
        return false;
    }
    lit_ = {litShader_.uniform("uViewProj"), litShader_.uniform("uModel"), litShader_.uniform("uTextures")};
    unlit_ = {unlitShader_.uniform("uViewProj"), unlitShader_.uniform("uTextures")};
    terrain_ = {terrainShader_.uniform("uViewProj"), terrainShader_.uniform("uTextures"),
                terrainShader_.uniform("uTileSize")};
    litLighting_.lookup(litShader_);
    terrainLighting_.lookup(terrainShader_);
    return ok;
}

bool RpgApp::loadMaterials() {
    if (!materials_.load(kMaterialsPath)) {
        return materials_.textures().layers() > 0;  // keep going on the previous materials
    }
    galleryDirty_ = true;
    return true;
}

TerrainLayers RpgApp::terrainLayers() const {
    TerrainLayers layers;
    layers.grass = materials_.layerOf("grass");
    layers.dirt = materials_.layerOf("dirt");
    layers.sand = materials_.layerOf("sand");
    layers.rock = materials_.layerOf("rock");
    layers.snow = materials_.layerOf("snow");
    layers.water = materials_.layerOf("water");
    return layers;
}

// Material layers can move on reload, so everything that stores them is rebuilt.
void RpgApp::rebuildAfterMaterialsChange() {
    galleryDirty_ = true;
    buildShowcase();
    world_.reset(seed_, terrainLayers());
    world_.preload(camera_.position);
}

// Every material on a cube, in a ring around a small cobble platform.
void RpgApp::buildShowcase() {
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
    showcase_.upload(mesh);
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
        view_ = nextView(view_);
    }

    prevCamera_ = camera_;
    prevOrbitAngle_ = orbitAngle_;
    if (view_ == View::World) {
        tickWorld(ctx);
    } else if (view_ == View::Showcase) {
        if (input.pressed(engine::Key::Space)) orbitPaused_ = !orbitPaused_;
        if (!orbitPaused_) orbitAngle_ += kOrbitRadiansPerSecond * static_cast<float>(ctx.tickSeconds);
        if (orbitAngle_ > engine::kTwoPi) {  // wrap both so the blend stays continuous
            orbitAngle_ -= engine::kTwoPi;
            prevOrbitAngle_ -= engine::kTwoPi;
        }
    }

    const bool wantCapture = view_ == View::World && input.mouseDown(engine::MouseButton::Right);
    if (wantCapture != mouseCaptured_) {
        ctx.window.setRelativeMouseMode(wantCapture);
        mouseCaptured_ = wantCapture;
    }
}

void RpgApp::tickWorld(engine::AppContext& ctx) {
    const std::uint32_t seed = seed_;
    camera_.tick(ctx.input, static_cast<float>(ctx.tickSeconds),
                 [seed](float x, float z) { return std::max(terrainHeight(seed, x, z), kSeaLevel); });
}

void RpgApp::render(engine::AppContext& ctx, float alpha) {
    if (reloadRequested_) {
        reloadRequested_ = false;
        const bool shadersOk = loadShaders();
        const bool materialsOk = materials_.load(kMaterialsPath);
        if (materialsOk) {
            rebuildAfterMaterialsChange();
        }
        engine::logInfo("reload: shaders %s, materials %s", shadersOk ? "ok" : "FAILED", materialsOk ? "ok" : "FAILED");
    }

    switch (view_) {
        case View::World: renderWorld(ctx, alpha); break;
        case View::Showcase: renderShowcase(ctx, alpha); break;
        case View::Materials:
        case View::Patterns: renderGallery(ctx); break;
    }
}

float RpgApp::aspect(const engine::AppContext& ctx) const {
    const int width = ctx.window.pixelWidth();
    const int height = ctx.window.pixelHeight();
    return height > 0 ? static_cast<float>(width) / static_cast<float>(height) : 1.0f;
}

void RpgApp::renderWorld(engine::AppContext& ctx, float alpha) {
    const FlyCamera camera = FlyCamera::blend(prevCamera_, camera_, alpha);
    world_.update(camera.position, kChunkBudgetNs);

    clearTo(Pal::Sky);
    gl::Enable(gl::DEPTH_TEST);
    gl::Enable(gl::CULL_FACE);

    const float viewDistance = world_.viewDistance();
    const Mat4 viewProj =
        engine::perspective(engine::radians(60.0f), aspect(ctx), 0.1f, viewDistance + kChunkSize) * camera.view();

    LightingSettings lighting = defaultLighting(linearLighting_);
    lighting.fogStart = viewDistance * 0.6f;
    lighting.fogEnd = viewDistance * 0.95f;  // fully fogged before chunks pop in

    terrainShader_.bind();
    materials_.textures().bind(0);
    engine::setUniform(terrain_.textures, 0);
    engine::setUniform(terrain_.viewProj, viewProj);
    engine::setUniform(terrain_.tileSize, kTerrainTileSize);
    terrainLighting_.apply(lighting, camera.position);
    world_.draw(engine::Frustum::fromViewProj(viewProj));

    char status[200];
    std::snprintf(status, sizeof(status),
                  "World  pos %.0f %.0f %.0f  |  chunks %d drawn / %d loaded, %.2f ms each  |  "
                  "RMB look, WASD, Space/Ctrl, Shift",
                  static_cast<double>(camera.position.x), static_cast<double>(camera.position.y),
                  static_cast<double>(camera.position.z), world_.drawnChunks(),
                  static_cast<int>(world_.loadedChunks()), world_.averageGenerateMs());
    ctx.status = status;
}

void RpgApp::renderShowcase(engine::AppContext& ctx, float alpha) {
    ctx.status = "Showcase  (Tab: next view, Space: pause orbit)";
    clearTo(Pal::Sky);
    gl::Enable(gl::DEPTH_TEST);
    gl::Enable(gl::CULL_FACE);

    const float orbit = engine::lerp(prevOrbitAngle_, orbitAngle_, alpha);
    const Vec3 eye{9.0f * std::cos(orbit), 4.5f, 9.0f * std::sin(orbit)};
    const Mat4 viewProj = engine::perspective(engine::radians(55.0f), aspect(ctx), 0.1f, 500.0f) *
                          engine::lookAt(eye, {0.0f, 0.4f, 0.0f}, {0.0f, 1.0f, 0.0f});

    litShader_.bind();
    materials_.textures().bind(0);
    engine::setUniform(lit_.textures, 0);
    engine::setUniform(lit_.viewProj, viewProj);
    engine::setUniform(lit_.model, Mat4{});
    litLighting_.apply(defaultLighting(linearLighting_), eye);
    showcase_.draw();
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

    clearTo(Pal::Cream);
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
