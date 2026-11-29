#pragma once

#include <array>
#include <string_view>

#include "engine/anim/rig.h"
#include "engine/gfx/skinned_mesh.h"
#include "engine/math/vec.h"
#include "game/character/appearance.h"
#include "game/character/character_db.h"
#include "game/materials.h"

namespace rpg {

// The most bones a character rig may have (shaders/character.vert's uBones array).
inline constexpr int kMaxCharacterBones = 32;

// Sockets every humanoid has (Rig::socket finds them by name). Frames at rest: x right,
// y up, facing -Z, like the model.
inline constexpr std::string_view kSocketRightHand = "hand_r";  // weapon grip, in the right palm
inline constexpr std::string_view kSocketLeftHand = "hand_l";   // shield or off-hand
inline constexpr std::string_view kSocketBack = "back";         // sheathed weapons, on the upper back
inline constexpr std::string_view kSocketHeadTop = "head_top";  // hats and helmets, on top of the hair

// The humanoid rig's bones by role (-1 where this character has none). The rig:
//   root (pelvis) -> body (torso) -> head -> ear_l, ear_r, hair (ponytail, braids)
//                                -> arm_l, arm_r, wing_l, wing_r, cape
//                 -> leg_l, leg_r, tail_1 -> tail_2 -> tail_3
// Arms and legs hang straight down at rest; animation splays the arms.
struct HumanoidBones {
    int root = -1, body = -1, head = -1;
    int armL = -1, armR = -1, legL = -1, legR = -1;
    int earL = -1, earR = -1, hair = -1, cape = -1, wingL = -1, wingR = -1;
    std::array<int, 3> tail{-1, -1, -1};
};

// What animation and the game need to know about a built character.
struct CharacterShape {
    HumanoidBones bones;
    float height = 1.45f;    // top of the head, meters: the race's height
    float scale = 1.0f;      // meters per human unit (the human figure is 1.45 m)
    float hipHeight = 0.36f;
    float armLength = 0.27f;  // shoulder to the middle of the hand, meters
    float radius = 0.3f;      // collision circle that covers the body
    EarShape ears = EarShape::Round;
    bool hasEars = false;
    TailShape tail = TailShape::Cat;
    bool hasTail = false;
    WingShape wings = WingShape::Fairy;
    bool hasWings = false;
    engine::Vec3 boundsMin, boundsMax;  // the rest pose, hats and wings included
};

// A built character: the skinned mesh (rest pose, model space, feet at the origin,
// facing -Z) and its rig. Pure CPU; upload the mesh with engine::Mesh.
struct CharacterBuild {
    engine::SkinnedMeshData mesh;
    engine::Rig rig;
    CharacterShape shape;
};

// Assembles a character from its parts: body proportions and features from the race,
// hair, then the outfit's pieces slot by slot (resolveOutfit). Materials are looked up
// by name (missing ones fall back to flat colors). Unknown races or styles fall back to
// the first defined. Pure.
CharacterBuild buildCharacter(const CharacterDb& db, const Appearance& appearance, const MaterialLookup& layerOf);

// The race's height without building anything (camera targets, prompts).
float characterHeight(const CharacterDb& db, const Appearance& appearance);

}  // namespace rpg
