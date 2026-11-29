#pragma once

#include <cstdint>

#include "engine/app/app.h"
#include "engine/gfx/mesh.h"
#include "engine/gfx/shader.h"
#include "game/gallery.h"
#include "game/lighting.h"
#include "game/materials.h"
#include "game/world/fly_camera.h"
#include "game/world/world.h"

namespace rpg {

enum class View {
    World,      // the streamed terrain, explored with the fly camera
    Showcase,   // every material on a cube, with an orbiting camera
    Materials,  // 2D gallery of the materials
    Patterns,   // 2D gallery: every pattern on every palette
};

struct RpgOptions {
    bool linearLighting = true;
    View view = View::World;
    std::uint32_t seed = 1337;
};

class RpgApp final : public engine::App {
public:
    explicit RpgApp(RpgOptions options)
        : view_(options.view), linearLighting_(options.linearLighting), seed_(options.seed) {}

    bool init(engine::AppContext& ctx) override;
    void tick(engine::AppContext& ctx) override;
    void render(engine::AppContext& ctx, float alpha) override;

private:
    bool loadShaders();
    bool loadMaterials();
    void rebuildAfterMaterialsChange();
    void buildShowcase();
    TerrainLayers terrainLayers() const;

    void tickWorld(engine::AppContext& ctx);
    void renderWorld(engine::AppContext& ctx, float alpha);
    void renderShowcase(engine::AppContext& ctx, float alpha);
    void renderGallery(engine::AppContext& ctx);
    float aspect(const engine::AppContext& ctx) const;

    struct LitUniforms {
        GLint viewProj = -1, model = -1, textures = -1;
    };
    struct UnlitUniforms {
        GLint viewProj = -1, textures = -1;
    };
    struct TerrainUniforms {
        GLint viewProj = -1, textures = -1, tileSize = -1;
    };

    engine::Shader litShader_;
    engine::Shader unlitShader_;
    engine::Shader terrainShader_;
    LitUniforms lit_;
    UnlitUniforms unlit_;
    TerrainUniforms terrain_;
    LightingUniforms litLighting_;
    LightingUniforms terrainLighting_;

    Materials materials_;

    World world_;
    FlyCamera camera_;
    FlyCamera prevCamera_;  // previous tick, for render interpolation
    bool mouseCaptured_ = false;

    engine::Mesh showcase_;
    float orbitAngle_ = 0.6f;
    float prevOrbitAngle_ = 0.6f;
    bool orbitPaused_ = false;

    Gallery gallery_;
    bool galleryDirty_ = true;
    int galleryWidth_ = 0;
    int galleryHeight_ = 0;
    View galleryView_ = View::Materials;

    View view_;
    bool linearLighting_;
    std::uint32_t seed_;
    bool reloadRequested_ = false;
};

}  // namespace rpg
