#pragma once

#include "engine/app/app.h"
#include "engine/gfx/mesh.h"
#include "engine/gfx/shader.h"
#include "game/gallery.h"
#include "game/materials.h"

namespace rpg {

enum class View {
    Scene,      // every material on a cube, with an orbiting camera
    Materials,  // 2D gallery of the materials
    Patterns,   // 2D gallery: every pattern on every palette
};

struct RpgOptions {
    bool linearLighting = true;
    View view = View::Scene;
};

class RpgApp final : public engine::App {
public:
    explicit RpgApp(RpgOptions options) : view_(options.view), linearLighting_(options.linearLighting) {}

    bool init(engine::AppContext& ctx) override;
    void tick(engine::AppContext& ctx) override;
    void render(engine::AppContext& ctx, float alpha) override;

private:
    bool loadShaders();
    bool loadMaterials();
    void buildScene();
    void renderScene(engine::AppContext& ctx, float alpha);
    void renderGallery(engine::AppContext& ctx);

    struct LitUniforms {
        GLint viewProj = -1;
        GLint model = -1;
        GLint textures = -1;
        GLint linearLighting = -1;
        GLint sunDir = -1;
        GLint sunColor = -1;
        GLint sunIntensity = -1;
        GLint skyColor = -1;
        GLint groundColor = -1;
        GLint ambientIntensity = -1;
    };
    struct UnlitUniforms {
        GLint viewProj = -1;
        GLint textures = -1;
    };

    engine::Shader litShader_;
    engine::Shader unlitShader_;
    LitUniforms lit_;
    UnlitUniforms unlit_;

    Materials materials_;
    engine::Mesh scene_;
    Gallery gallery_;
    bool galleryDirty_ = true;
    int galleryWidth_ = 0;
    int galleryHeight_ = 0;
    View galleryView_ = View::Materials;

    // Simulation state: current and previous tick, so render can blend between them.
    float orbitAngle_ = 0.6f;
    float prevOrbitAngle_ = 0.6f;
    bool orbitPaused_ = false;

    View view_;
    bool linearLighting_;
    bool reloadRequested_ = false;
};

}  // namespace rpg
