#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>

#include "engine/gfx/fx.h"
#include "engine/gfx/shader.h"
#include "engine/gfx/texture_array.h"
#include "engine/math/frustum.h"
#include "engine/math/mat4.h"
#include "game/character/character_renderer.h"
#include "game/env/time_of_day.h"
#include "game/lighting.h"
#include "game/palette.h"
#include "game/render/camera_fade.h"
#include "game/render/sky_renderer.h"

namespace rpg {

class World;

// Draws the World view, pass by pass, in this order: the sky (dome, stars, clouds), the
// terrain with its water, the settlements' ground paint, blob shadows under props, the
// big props and buildings, the detail props, then whatever the game draws with the lit
// shader (ground items, chests), the characters, the arrows, and finally the blended
// effects. It owns the world's shaders; RpgApp only says what to draw.
//
// Everything that follows the time of day reads the frame's SkyState and LightingSettings:
// the shared lighting uniforms (with the lamps), the sky, the night glow of windows and
// lanterns, the water's glints.
class WorldRenderer {
public:
    static constexpr int kMaxPushers = 8;  // lit.vert's kMaxPushers

    // Every shader under shaderDir. Keeps the old programs when one fails (hot reload).
    bool load(const std::string& shaderDir);
    // Seed-dependent meshes (stars, clouds).
    void setSeed(std::uint32_t seed) { sky_.build(seed); }
    // Texture layers with a special part: water (-1: none) and the materials that glow at
    // night (window glass, lanterns).
    void setLayers(int water, std::array<int, 4> glowing);

    struct Frame {
        engine::Mat4 view;
        float fovY = 1.0f;
        float aspect = 1.0f;
        float farPlane = 500.0f;
        engine::Vec3 eye;
        // The point the follow camera looks at (the player's head): props between it and
        // the eye dither out. None with the free camera.
        std::optional<engine::Vec3> focus;
        int pixelWidth = 1, pixelHeight = 1;
        float time = 0.0f;       // uTime: wind sway, flicker, water; wraps every 60 s
        double seconds = 0.0;    // TimeOfDay::seconds (cloud drift)
        const SkyState* sky = nullptr;
        LightingSettings lighting;  // from the sky, with fog distances and lamps
        // Foliage benders: xyz the feet, w the reach (unused ones: w = 0).
        std::array<engine::Vec4, kMaxPushers> pushers{};
        CameraFadeSettings fade;

        // Derived by begin().
        engine::Mat4 viewProj;
        engine::Frustum frustum;
        engine::Vec3 camRight, camUp;
    };

    // Computes the frame's matrices, clears, draws the sky. Call first.
    void begin(Frame& frame);
    // Terrain (and water), ground paint, prop shadows, big props and details. Leaves the lit
    // shader bound with uModel = identity, for drawLit.
    void drawWorld(World& world, const Frame& frame);
    // More lit meshes with the world's settings (dither, glow, lamps): `draw` gets uModel's
    // location. Rebinds the lit shader if something else was drawn since.
    void drawLit(const Frame& frame, const std::function<void(GLint modelUniform)>& draw);
    // A see-through preview (a station about to be placed): lit meshes thinned out by an
    // ordered dither and tinted toward `tint`.
    void drawGhost(const Frame& frame, Pal tint, const std::function<void(GLint modelUniform)>& draw);
    // Characters: bodies, ink outlines, blob shadows (never dithered).
    void drawCharacters(std::span<const CharacterInstance> characters, const Frame& frame, float outlineWidth);
    // The blended effects batch, in one draw.
    void drawEffects(const engine::FxBatch& batch, const Frame& frame);

    // --- the other views ----------------------------------------------------------------
    // The lit shader with plain lighting and none of the world's extras.
    GLint bindPlainLit(const engine::Mat4& viewProj, const LightingSettings& lighting, engine::Vec3 eye);
    // The unlit shader with a 2D pixel projection (galleries).
    GLint bindUnlit2D(const engine::Mat4& projection);
    CharacterRenderer& characters() { return characters_; }
    void setTextures(const engine::TextureArray* textures) { textures_ = textures; }

    int skyDrawCalls() const { return sky_.lastDrawCalls(); }
    int effectDrawCalls() const { return fx_.lastDrawCalls(); }

private:
    struct LitUniforms {
        GLint viewProj = -1, model = -1, textures = -1, time = -1, sink = -1, pushers = -1, cameraFade = -1, focus = -1,
              ditherPixel = -1, glowLayers = -1, nightGlow = -1, glowColor = -1, flash = -1, flashColor = -1, ghost = -1;
    };
    struct UnlitUniforms {
        GLint viewProj = -1, model = -1, textures = -1, opacity = -1, fade = -1, cameraPos = -1;
    };
    struct TerrainUniforms {
        GLint viewProj = -1, textures = -1, tileSize = -1, waterLayer = -1, time = -1, foamColor = -1, wetColor = -1,
              sparkle = -1;
    };
    void bindWorldLit(const Frame& frame);

    engine::Shader lit_, unlit_, terrain_;
    LitUniforms litU_;
    UnlitUniforms unlitU_;
    TerrainUniforms terrainU_;
    LightingUniforms litLighting_, terrainLighting_;
    CharacterRenderer characters_;
    engine::FxRenderer fx_;
    SkyRenderer sky_;
    const engine::TextureArray* textures_ = nullptr;
    int waterLayer_ = -1;
    std::array<int, 4> glowLayers_{-1, -1, -1, -1};
};

}  // namespace rpg
