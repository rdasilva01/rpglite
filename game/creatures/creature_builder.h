#pragma once

#include <array>
#include <cstdint>

#include "engine/anim/rig.h"
#include "engine/gfx/skinned_mesh.h"
#include "engine/math/vec.h"
#include "game/palette.h"
#include "game/creatures/creature_db.h"
#include "game/creatures/creature_skin.h"
#include "game/creatures/locomotion.h"
#include "game/creatures/skeleton.h"
#include "game/materials.h"

namespace rpg {

// The most bones a creature's rig has: the skeleton's worst case (a root, 5 spine bones, the
// head, 4 tail bones and 3 pairs of 3-segment limbs: 29) and two ears: 31, within the
// character shader's 32.
inline constexpr int kMaxCreatureBones = 32;

// About how many vertices a creature's skin is meshed into (the parts on it come on top).
inline constexpr float kCreatureDetail = 6000.0f;

// What animation and the simulation need to know about a body, at size 1 (an individual's
// Size gene scales the whole model). All of it follows from the skeleton (skeleton.h), so
// it costs no mesh: the simulation asks for it when a creature spawns.
struct CreatureShape {
    Locomotion move;         // how such a body gets along (locomotion.h): read from the skeleton, like the rest
    float height = 1.0f;     // top of the head or body, meters (horns, ears and such not counted)
    float length = 1.0f;     // nose to rump
    float radius = 0.3f;     // collision and hit circle
    float bodyY = 0.5f;      // the root's pivot height
    float lieDrop = 0.3f;    // how far the root drops when it lies on its side
    float legLength = 0.3f;  // the first leg pair's hip above the ground (0 without legs)
    float clearance = 0.1f;  // its belly above the ground
    float stride = 1.0f;     // meters a cycle covers at an easy walk (strideAt gives it at any speed)
    float graze = 0.7f;      // radians: how far the neck bends down to reach the ground
    engine::Vec3 head;       // the skull's center, model space
    engine::Vec3 forward{0.0f, 0.0f, -1.0f};  // where the head faces
    engine::Vec3 boundsMin, boundsMax;  // the rest pose, everything included (without a mesh: the body)

    // The bones, by role (see Skeleton):
    //   root -> spine_1 .. spine_n -> head (-> ear_r, ear_l);  root -> tail_1 .. tail_n
    //   limb<k>_<segment>_r / _l under the root or the spine bone that ends where they hang
    int rootBone = 0, headBone = -1;
    int spineBones = 0;
    std::array<int, kMaxSpineBones> spine{};
    std::array<engine::Vec3, kMaxSpineBones + 1> joints;  // the spine's, rump to skull, at rest
    int neckFrom = 0;  // the spine bones from this one on are the neck: ahead of the foremost limbs
    int tailBones = 0;
    std::array<int, kMaxTailBones> tail{};
    int limbCount = 0;  // pairs
    std::array<SkeletonLimb, kMaxLimbPairs> limbs;
    int legPairs = 0;
    int earR = -1, earL = -1;
};

// A family's typical body (spawning spaces groups by it).
CreatureShape creatureShape(const CreatureDef& def);
// An individual's shape, bones included, without building anything. Pass meshGenome(genome)
// for the shape of the model that's drawn.
CreatureShape creatureShape(const Genome& genome);

// A built creature: the skinned mesh (rest pose, model space, feet at the origin, facing
// -Z, at size 1), its rig and its shape. Pure CPU, so models can be built off the main
// thread.
//
// Every body is built the same way, whatever it is:
//   1. the skeleton the genes describe (buildSkeleton);
//   2. one skin over it (CreatureSkin): the spine with the head, the tail, the legs and
//      arms, and the soft parts, which are more chains melted into the same surface: ears,
//      manes, crests, a fleece. Paint is zones along the chains (belly, head, snout, socks,
//      feet, the tail's tip), cut cleanly into the one mesh;
//   3. hard parts seated in the skin: horns, tusks, beaks and bills, noses, spines, beards,
//      and wings (pieces on the wing limbs' bones, folded along the body at rest);
//   4. what is painted on the skin, laid on it wherever its shape puts it and flagged
//      no-outline: eyes with their shines, blush, spots, the aspect's marks.
// `db` gives the elements and aspects; `layerOf` the coat materials (missing ones are flat
// colors); `detail` is about how many vertices the skin gets (fewer: coarser and much
// quicker to build, the rig and shape the same).
//
// Every creature has a face that reads, whatever its genes say:
//   - its eyes are at least kEyeFloor of its bulk (the root of its height times its length)
//     and no bigger than its skull has room for;
//   - they are drawn in a color that shows on its head: its eye color where that is far
//     enough from the head's in lightness, else Black, or Cream on a dark head (eyeColorOn);
//   - nothing soft covers them: ears, fleece, manes and crests are cut away round the eyes
//     and in front of them (SkinClear), and a ruff stays behind the face: on a neck too
//     short or thick for it, it sits further back or is left out.
inline constexpr float kEyeFloor = 0.03f;  // an eye's half height, of the bulk (the families' own are 0.04 and up)
// How light a palette color is, 0 black .. 1 white.
float lightness(Pal color);
// The color eyes are drawn in on a head of a color.
Pal eyeColorOn(Pal eyes, Pal head);

// A built creature's right eye (the left is its mirror): where it lies on the skin, the
// skin's normal there, its half width and half height, and its color on the head's.
struct CreatureFace {
    engine::Vec3 eye, normal{0.0f, 0.0f, -1.0f};
    float eyeWidth = 0.0f, eyeHeight = 0.0f;
    Pal eyeColor = Pal::Black, headColor = Pal::Cream;
};

struct CreatureBuild {
    engine::SkinnedMeshData mesh;
    engine::Rig rig;
    CreatureShape shape;
    CreatureFace face;
    SkinStats skin;  // the skin's mesher numbers (timing, tests)
};
CreatureBuild buildCreature(const Genome& genome, const CreatureDb& db, const MaterialLookup& layerOf,
                            float detail = kCreatureDetail);

}  // namespace rpg
