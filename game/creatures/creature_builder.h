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
    std::array<float, kMaxSpineBones + 1> girth{};        // the body's half width at each of them
    int neckFrom = 0;  // the spine bones from this one on are the neck: ahead of the foremost limbs
    int tailBones = 0;
    std::array<int, kMaxTailBones> tail{};
    int limbCount = 0;  // pairs
    std::array<SkeletonLimb, kMaxLimbPairs> limbs;
    int legPairs = 0;
    int earR = -1, earL = -1;
    // A mouth that opens (the Fierce and Teeth genes on a muzzle): the lower jaw's bone, under
    // the head (-1: none), and how wide it opens at most, 0..1 of kJawGape.
    int jawBone = -1;
    float jawOpen = 0.0f;
    // Bat wings: each wing is built shut (its hand's fan and the sail from it to the body
    // pressed up under its arm), and the pose opens it by scaling the wing's first bone along
    // Y by up to this (kWingFan; batWingPose), and shuts it further folded. 0: its wings have no fan.
    float wingFan = 0.0f;
    // ...and how far from the model's middle line, and as high, such a wing's tip gets
    // spread and beating: past the rest pose's bounds (what is drawn is culled by it). Only a
    // built creature's shape has it (buildCreature: it takes the skin's flank); creatureShape
    // alone leaves it 0.
    float wingSpan = 0.0f;
};

// How much deeper a bat wing's open fan is than the folded one, how far down it hangs for
// its leading finger's length, how steeply that finger rises when the fan is open, and how
// much it droops toward its tip while the wing lies folded.
inline constexpr float kWingFan = 4.0f;
inline constexpr float kFanDepth = 0.95f;
inline constexpr float kFanRise = 0.4f;
inline constexpr float kFanDroop = 0.07f;
// How a bat wing spreads: its arm swings out from the flank to kWingSwing from straight back
// and rises (the first bone's yaw and roll, radians), and the joints after it unfold to
// kWingUnfold further round by the hand (yaws: the folded wing's hinges are upright).
inline constexpr float kWingSwing = 1.2f;
inline constexpr float kWingRaise = 0.32f;
inline constexpr float kWingUnfold = 0.18f;
inline constexpr float kWingBeat = 0.42f;  // how far up and down from there a beat rolls the arm
// A wing that is carried (SkeletonLimb::carry, 0..1) never lies folded. By 1 a wing of three
// bones stands over the back, held kCarryOpen of the way open (so its arm is out from the
// flank and its sail shows from every side, walking too): the forearm rises from the elbow
// forward, out and up to a wrist high above the shoulder (kCarryLift: its pitch, under the
// wing's scale, which makes it steep), and the hand sweeps back, out and down from there
// (kCarryDip: its own pitch), its fan hanging from it kCarryFan open. kCarryTurn is how far
// each bone's heading is from where it lies at that spread (radians: toward its side
// positive) and kCarryRoll how far the whole wing leans in over the back. The first levels
// raise it most (the carry is eased out), so half way there the sail already stands open.
// The pose gives way as the wing spreads wide, where a carried wing is rolled kCarryWide
// further up than a folding one. (A wing of fewer bones has no forearm to raise: it is
// rolled up by kCarryRaise instead.)
inline constexpr float kCarryTurn[3] = {0.14f, -0.8f, 0.62f};
inline constexpr float kCarryLift = 0.32f, kCarryDip = 0.24f, kCarryRoll = 0.12f, kCarryFan = 1.0f, kCarryRaise = 0.9f;
inline constexpr float kCarryOpen = 0.55f;  // how far open a carried wing's arm is at rest
inline constexpr float kCarryWide = 0.5f;  // how much further up than kWingRaise a carried wing is rolled when it spreads wide

// Folded, a bat wing is pressed further shut than it is built: its hand's fan to
// kWingGather of that (the fingers gathered into a bundle along the flank), and what hangs
// from the arm before the hand to kWingTuck of it, so the sail's inner leaves draw up into
// the arm and a folded wing is its arm, its gathered fingers and one outline.
inline constexpr float kWingGather = 0.6f;
inline constexpr float kWingTuck = 0.25f;

// A bat wing's pose (SkeletonLimb::membrane), `spread` 0 as it lies folded .. 1 wide: the
// turn of each of its right bones (Euler; mirrorRotation gives the left one's), the scale
// of its first bone, which opens the whole wing downward (its hand's fan and its sail are
// built shut), and the hand's own scale on top of that (a wing of one bone has the one).
// Every hinge turns about the vertical, which those scales leave alone, so the wing opens
// like a folding screen whatever is on it. creature_anim poses wings with it and adds the
// beat; the builder lays the sail out as it hangs at spread 1.
struct BatWingPose {
    std::array<engine::Vec3, kMaxLimbSegments> turn;
    engine::Vec3 scale{1.0f, 1.0f, 1.0f};
    engine::Vec3 hand{1.0f, 1.0f, 1.0f};
};
// `carry`: how much of the carried pose it keeps while it isn't spread (SkeletonLimb::carry).
BatWingPose batWingPose(const SkeletonLimb& wing, float spread, float carry = 0.0f);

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
// A fierce face (the Fierce gene, 0..1) narrows its eyes: by 1 an eye is kFierceWide times as
// wide and kFierceLow times as tall as the same eye wide open, slanted kFierceSlant down
// toward the muzzle, under a brow ridge that never reaches over it.
inline constexpr float kFierceWide = 1.35f, kFierceLow = 0.7f, kFierceSlant = 0.42f;
// Its brow comes down over the eye: by 1 it hides kBrowIn of the eye's height at the corner
// toward the muzzle and kBrowOut at the other, so the eye that shows is a slanted wedge.
inline constexpr float kBrowIn = 0.46f, kBrowOut = 0.06f;
// Round the eye a dark socket grows, kFierceRim of the eye's size wide; a dark eye lights up
// an iris kFierceIris of its size.
inline constexpr float kFierceRim = 0.07f, kFierceIris = 0.88f;
// On a head with a muzzle the eyes also move: by 1 kFierceHigh (radians) up the head, and
// out to where they clear the muzzle's side by kFierceBeside of their size seen from the
// front (no further round than kFierceOut from straight ahead).
inline constexpr float kFierceHigh = 0.2f, kFierceBeside = 0.1f, kFierceOut = 0.95f;
// A mouth: how far down its muzzle's section the lips part, and how far the jaw drops wide open (radians).
inline constexpr float kMouthLow = 0.32f;
inline constexpr float kJawGape = 0.85f;
// A roar aims the muzzle this far above level (radians), wherever the head points at rest.
inline constexpr float kRoarAim = 0.36f;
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
