#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "engine/anim/rig.h"
#include "engine/math/vec.h"
#include "game/creatures/creature_skin.h"

namespace rpg {

// --- a body is a skeleton with thickness ---------------------------------------------------------
//
// Every creature is the same kind of thing: a spine of a few bones with a cross section at
// every joint, its front end the head; a tail of a few bones; and pairs of limbs of one to
// three segments hanging from spine joints, each joint bending forward or back: legs that
// reach the ground, arms that hang free, wings. One skin wraps all of it (creature_skin.h).
// A fox, a duck, a slime and a six-legged thing differ only in these numbers, which the
// genome carries (genome.h): the counts, and measures for the most joints there can be, so
// a creature can grow a bone or a pair of limbs by turning a count up.
//
// The worst case is the rig's size: a root, 5 spine bones, the head, 4 tail bones, 3 pairs
// of 3-segment limbs and two ears are 31 bones, within the character shader's 32.

inline constexpr int kMaxSpineBones = 5;
inline constexpr int kMaxTailBones = 4;
inline constexpr int kMaxLimbPairs = 3;
inline constexpr int kMaxLimbSegments = 3;

enum class LimbKind : std::uint8_t { Leg, Arm, Wing };

// A spine bone, from the rump forward: its length, how far it turns up from the bone
// before it (the first: from level, so it is the body's pitch), and the section at its far
// joint (half a width and half a height, meters). The last bone ends in the skull, whose
// section is the head's.
struct SpineBonePlan {
    float length = 0.2f;
    float bend = 0.0f;  // degrees
    float width = 0.12f;
    float height = 0.12f;
};

struct LimbPlan {
    LimbKind kind = LimbKind::Leg;
    int at = 0;        // the spine joint it hangs from: 0 the rump .. `spine` the skull
    int segments = 2;  // 1..3
    float side = 0.6f;   // how far out on that joint's section its root sits (a share of the half width)
    float set = -0.3f;   // and how high (a share of the half height: -1 underneath .. 1 on top)
    std::array<float, kMaxLimbSegments> length{0.18f, 0.18f, 0.1f};                // each segment, meters
    std::array<float, kMaxLimbSegments + 1> thick{0.07f, 0.05f, 0.04f, 0.035f};   // radius at the root, each joint, the end
    // Each joint's bend, degrees: + the joint points forward (a knee), - back (a hock, an
    // elbow). A leg's bends are how it stands at ease; it folds further where the body
    // is lower than it is long, the same way round.
    std::array<float, kMaxLimbSegments - 1> bend{30.0f, -40.0f};
    float rake = 0.0f;  // legs: how far the foot stands ahead of the hip, degrees; arms: how far forward they hang;
                        // wings (which lie folded back along the body): how far the tip is raised
    float foot = 1.0f;  // the paw's or hand's size for the end's thickness (0: none)
    // A wing of skin (a bat's, a dragon's): it lies folded level against the flank like a
    // folding screen, each joint a hinge about the vertical. With three segments that is a Z
    // seen from above: the upper arm back along the ribs, the forearm doubled forward to the
    // shoulder, the hand back again over it. Its bends and rake aren't read, and its lengths
    // are the most it is: a wing too long to fold away on its body (its hand would end past
    // the rump) is built that much smaller (SkeletonLimb::length says what it came to). It
    // isn't a gene of its own: the genome's wing style says it (skeletonOf).
    bool membrane = false;
    // A leg's sprawl, 0..1: its elbow or knee points out to the side instead of along the
    // body (the plane it bends in turned about the line from its root to its foot, the way
    // its first joint leans, kSprawlTurn at 1), it stands folded by at least kSprawlFold of
    // its length at 1 (so there is an elbow to point), and its foot stands outside its root
    // (the whole leg tipped out, kSprawlTilt at 1), toes forward. 0: a leg under the body, as
    // every one was. Legs only.
    float sprawl = 0.0f;
    // A wing's carriage, 0..1: 0 it lies folded on the flank; 1 it is carried raised and half
    // open. A carried wing needn't fold away on the body, so the fit above eases with it.
    float carry = 0.0f;
};
inline constexpr float kSprawlTurn = 1.2f;  // radians
inline constexpr float kSprawlTilt = 0.3f;
inline constexpr float kSprawlFold = 0.14f;
// How thick such a wing's arm is across the folded wing, of its thickness: a strap lying on
// the skin, so the leaves of the screen stack close to the body.
inline constexpr float kWingArmFlat = 0.3f;

struct SkeletonPlan {
    int spine = 3;  // bones, 1..kMaxSpineBones
    float rumpWidth = 0.12f, rumpHeight = 0.12f;  // the first joint's section
    std::array<SpineBonePlan, kMaxSpineBones> bones;
    // The head: the skull is the last spine joint; the muzzle grows out of it.
    float headBend = 0.0f;       // where the muzzle points: degrees up from the last spine bone
    float muzzle = 0.12f;        // how far it reaches beyond the skull, meters
    float muzzleWidth = 0.06f, muzzleHeight = 0.05f;  // its section where it leaves the skull
    float nose = 0.6f;           // the tip's section, relative to that
    float muzzleSet = -0.25f;    // how low on the skull it sits (a share of the skull's half height)
    int tail = 0;                // bones, 0..kMaxTailBones
    float tailLength = 0.3f;     // all of it, meters
    float tailRaise = 0.0f;      // degrees up from straight back
    float tailCurl = 0.0f;       // each further bone's turn upward, degrees
    std::array<float, kMaxTailBones + 1> tailThick{0.04f, 0.05f, 0.05f, 0.04f, 0.02f};  // radius at each joint
    float tailFlat = 1.0f;       // its width for its thickness (a beaver's 3, a fish's 0.4)
    int limbs = 0;               // pairs, 0..kMaxLimbPairs
    std::array<LimbPlan, kMaxLimbPairs> limb;
};

// One pair of limbs as built: the bones of both sides, and the right one's joints at rest.
struct SkeletonLimb {
    LimbKind kind = LimbKind::Leg;
    int segments = 0;
    int at = 0;      // the spine joint the pair hangs from
    int parent = 0;  // and the bone that ends there
    std::array<int, kMaxLimbSegments> right{-1, -1, -1}, left{-1, -1, -1};
    std::array<engine::Vec3, kMaxLimbSegments + 1> joint;  // root first, model space
    std::array<float, kMaxLimbSegments> length{};
    std::array<float, kMaxLimbSegments + 1> thick{};  // the radius at each joint
    std::array<float, kMaxLimbSegments - 1> bend{};  // as it stands, degrees: the sign is the joint's direction
    float footLength = 0.0f;  // how far the paw reaches ahead of the last joint
    float sole = 0.0f;        // the last joint's height above the ground when the foot is down
    int chain = -1;           // its skin chain (wings: none)
    bool membrane = false;    // a wing that folds like a screen (LimbPlan::membrane)
    float sprawl = 0.0f;      // LimbPlan::sprawl (legs)
    float carry = 0.0f;       // LimbPlan::carry (wings)
    engine::Vec3 pole{0.0f, 0.0f, -1.0f};  // a sprawled leg's: where its first joint points from the line hip to foot, at rest
    // How far it would stand folded (0: straight .. 1) if no leg of its body sprawled: what its
    // way of going is read from (locomotion.h), so bending the legs outward changes how they
    // look and not whether the creature walks or hops. Under 0 (no leg sprawls): as it stands.
    float fold = -1.0f;
};

// A skeleton at rest: the rig (bones are unrotated at rest, as every rig's), the chains
// its skin is made of, and what animation and the simulation read. Model space: meters,
// standing on y = 0, facing -Z, centered between its feet.
struct Skeleton {
    engine::Rig rig;
    std::vector<int> mirror;  // every bone's twin on the other side (itself on the midline)
    int root = 0, head = -1;
    int spineBones = 0, tailBones = 0;
    std::array<int, kMaxSpineBones> spine{};  // rump to neck
    std::array<int, kMaxTailBones> tail{};
    std::vector<SkeletonLimb> limbs;
    std::vector<engine::Vec3> joints;  // the spine's, rump to skull
    std::vector<engine::Vec3> tailJoints;
    engine::Vec3 skull, nose;          // the skull's center and the muzzle's tip
    engine::Vec3 forward, up;          // where the head faces and its up
    float skullWidth = 0.1f, skullHeight = 0.1f, skullLength = 0.1f;  // half extents
    float muzzleHeight = 0.05f;
    // Chain 0 is the spine with the head (its joints: the spine's up to the neck, the nape
    // that hands the skin to the head bone, the skull, the muzzle's root and its tip),
    // then the tail if there is one (tailChain), then each pair's right limb (legs and arms;
    // wings are built apart).
    std::vector<SkinChain> chains;
    int tailChain = -1;
    float napeAt = 0.0f, skullAt = 0.0f;  // where those are along chain 0, in joints
    int legPairs = 0;
    float legLength = 0.0f;   // the first leg pair's hip above the ground (0 without legs)
    float pitch = 0.0f;       // the first spine bone's, radians
};

Skeleton buildSkeleton(const SkeletonPlan& plan);

}  // namespace rpg
