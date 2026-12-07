#pragma once

#include <span>
#include <string>

#include "engine/anim/rig.h"
#include "engine/gfx/mesh.h"
#include "engine/gfx/shader.h"
#include "engine/gfx/texture_array.h"
#include "engine/math/mat4.h"
#include "game/character/character_anim.h"
#include "game/character/character_builder.h"
#include "game/lighting.h"
#include "game/player/player.h"

namespace rpg {

// A character on the GPU: its skinned mesh, with the rig and shape animation needs.
class CharacterModel {
public:
    void upload(const CharacterBuild& build);
    // The rig and the shape alone, without a mesh: CPU only, so tests can pose a character.
    void assign(const CharacterBuild& build);
    void clear();
    bool empty() const { return mesh_.empty(); }
    bool rigged() const { return rig_.size() > 0; }  // posable (uploaded or assigned)
    const engine::Mesh& mesh() const { return mesh_; }
    const engine::Rig& rig() const { return rig_; }
    const CharacterShape& shape() const { return shape_; }

private:
    engine::Mesh mesh_;
    engine::Rig rig_;
    CharacterShape shape_;
};

// One character to draw this frame.
struct CharacterInstance {
    const CharacterModel* model = nullptr;  // none: only its shadow is drawn (a long body's shadow in pieces)
    engine::Mat4 world;  // translation(feet) * rotationY(facing)
    BoneMatrices skin;   // poseMatrices' skinning matrices
    float flash = 0.0f;  // white hit flash, 0..1
    // Its ink line drawn this far behind where it is (meters; 0: where it is): it then shows
    // round the silhouette only, not where the skin folds onto itself (creatures: one skin
    // that bends anywhere).
    float inkBack = 0.0f;
    engine::Mat4 shadow = engine::scaling({});  // the blob shadow's unit disc (blobShadow); zero: none
};

// Places a character's blob shadow: a disc of `radius` on the ground under `feet`,
// tilted to the slope, shrinking while it's in the air.
engine::Mat4 blobShadow(engine::Vec3 feet, const GroundFn& ground, float radius);
// The same for a long body: an ellipse, `halfLength` along the way it faces (yaw, as
// characterWorld takes it) and `halfWidth` across.
engine::Mat4 blobShadow(engine::Vec3 feet, const GroundFn& ground, float halfWidth, float halfLength, float yaw);

// The model's world matrix: feet at `position`, facing `yaw` (0 faces -Z).
engine::Mat4 characterWorld(engine::Vec3 position, float yaw);

// Draws characters: one draw per body (lit, skinned, with uFlash), one per ink outline
// (inverted hull, skipping details), then their blob shadows, blended.
class CharacterRenderer {
public:
    // shaders/character.vert + lit.frag, character_outline.vert + outline.frag, unlit.*
    // (shadows). Keeps the old programs on failure, like Shader::loadFiles.
    bool load(const std::string& shaderDir);

    struct Frame {
        engine::Mat4 viewProj;
        engine::Vec3 eye;
        const LightingSettings* lighting = nullptr;
        const engine::TextureArray* textures = nullptr;  // the materials
        float outlineWidth = 0.018f;  // meters; 0 = no outline
        float shadowOpacity = 0.28f;
        engine::Vec2 shadowFade;      // unlit.frag's uFade: match the fog
    };
    void draw(std::span<const CharacterInstance> characters, const Frame& frame);

private:
    struct BodyUniforms {
        GLint viewProj = -1, model = -1, bones = -1, textures = -1, flash = -1, flashColor = -1;
    };
    struct OutlineUniforms {
        GLint viewProj = -1, model = -1, bones = -1, width = -1, color = -1, eye = -1, back = -1;
    };
    struct ShadowUniforms {
        GLint viewProj = -1, model = -1, opacity = -1, fade = -1, cameraPos = -1;
    };

    engine::Shader body_;
    engine::Shader outline_;
    engine::Shader shadow_;
    BodyUniforms bodyU_;
    OutlineUniforms outlineU_;
    ShadowUniforms shadowU_;
    LightingUniforms lighting_;
    engine::Mesh disc_;
};

}  // namespace rpg
