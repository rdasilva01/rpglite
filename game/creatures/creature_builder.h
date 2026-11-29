#pragma once

#include <cstdint>

#include "engine/anim/rig.h"
#include "engine/gfx/skinned_mesh.h"
#include "engine/math/vec.h"
#include "game/creatures/creature_db.h"
#include "game/materials.h"

namespace rpg {

// The bones of a creature by role (-1 where its plan has none). The rigs:
//   quadruped: root -> body -> neck -> head -> ear_l, ear_r
//                           -> tail_1 -> tail_2
//              root -> leg_fl, leg_fr, leg_bl, leg_br
//   bird:      root -> body -> neck -> head; body -> wing_l, wing_r, tail_1; root -> leg_l, leg_r
//   blob:      root -> body (scaled for squash and stretch; the face rides on it)
//   mushroom:  root -> body (the stem) -> cap; root -> foot_l, foot_r
// Two-legged plans keep their legs in legFL (left) and legFR (right).
struct CreatureBones {
    int root = -1, body = -1, neck = -1, head = -1, earL = -1, earR = -1;
    int legFL = -1, legFR = -1, legBL = -1, legBR = -1;
    int tail1 = -1, tail2 = -1, wingL = -1, wingR = -1, cap = -1;
};

// What animation and the simulation need to know about a species' body, before an
// individual's size variation (which scales the whole model).
struct CreatureShape {
    BodyPlan plan = BodyPlan::Quadruped;
    Gait gait = Gait::Walk;
    CreatureBones bones;
    float height = 1.0f;     // top of the head or body, meters (horns and antlers not counted)
    float length = 1.0f;     // front to back
    float radius = 0.3f;     // collision and hit circle
    float bodyY = 0.5f;      // the root's pivot height
    float lieDrop = 0.3f;    // how far the root drops when it lies on its side
    float legLength = 0.3f;  // hip to ground
    float stride = 1.0f;     // meters per walk cycle
    float hopHeight = 0.2f;  // hops and bounces
    float neckSlope = 0.7f;  // radians: how far the neck bends down to graze
    engine::Vec3 head;       // head center, model space (blobs: the face)
    engine::Vec3 boundsMin, boundsMax;  // the rest pose, everything included
};

// The shape alone, without building anything (the simulation uses it).
CreatureShape creatureShape(const CreatureDef& def);

// Which of the species' features (by index in def.features) an individual has: bit i.
// rollFeatures uses each feature's chance; allFeatures turns them all on.
std::uint32_t rollFeatures(const CreatureDef& def, std::uint32_t hash);
std::uint32_t allFeatures(const CreatureDef& def);

// A built creature: the skinned mesh (rest pose, model space, feet at the origin, facing
// -Z), its rig and its shape. Pure CPU, like buildCharacter: smooth shapes only, so the ink
// outline works; eyes, cheeks, spots and other small details are flagged no-outline.
struct CreatureBuild {
    engine::SkinnedMeshData mesh;
    engine::Rig rig;
    CreatureShape shape;
};
CreatureBuild buildCreature(const CreatureDef& def, int look, std::uint32_t features, const MaterialLookup& layerOf);

}  // namespace rpg
