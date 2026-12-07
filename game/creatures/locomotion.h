#pragma once

#include <cstdint>
#include <string_view>

#include "game/creatures/skeleton.h"

namespace rpg {

// --- how a creature moves comes from its body -------------------------------------------------
//
// Nothing says "this one hops": there is no gait gene and no table per family. One pure
// function reads a skeleton and says how such a body gets along, as shares that blend
// (never a switch), and the animation and the simulation both work from that reading. Breed
// or evolve a body and it moves differently by itself:
//
//   no legs       a long spine winds along, a wave running down it and the tail (the more
//                 bones, the more wave); a short round body bounces, squashing and
//                 stretching; in between it inches, gathering and reaching
//   one pair      alternate steps: short legs under a wide body waddle (it rolls over each
//                 planted foot), an upright spine strides like a biped
//   two pairs     a walk into a trot into a gallop
//   three pairs   a tripod scuttle
//   spring        legs folded sharply at rest (their standing length against their length
//                 stretched out), and stout: hind legs with much more of it than the front
//                 ones push off together, a hop, the front pair only catching the landing;
//                 more spring, higher and longer leaps and a deeper crouch before each
//                 (legs bent outward, LimbPlan::sprawl, fold a leg for its looks: that fold
//                 isn't spring, SkeletonLimb::fold)
//   leg length   strides follow the legs (the characters' pendulum scaling, strideFor),
//                 and the switch from walking to running comes earlier for short ones
//                 (speed squared over leg length)
//   splay         legs out at the sides of a long spine bend it left and right with each step:
//                 a lizard's scuttle on two pairs
//   weight        a thick body on short legs moves with clear weight shifts and little air
//                 time; a light one is quick and bouncy

// The share that leads, for labels and tests. A body is rarely only one of them.
enum class Manner : std::uint8_t { Walk, Stride, Waddle, Hop, Scuttle, Bounce, Slither, Inch };
std::string_view mannerName(Manner manner);

struct Locomotion {
    int legs = 0;  // pairs it walks on
    // With legs (each 0..1):
    float hop = 0.0f;      // it leaves the ground with every cycle, pushing off with both hind feet
    float waddle = 0.0f;   // it rolls over each planted foot
    float upright = 0.0f;  // an upright spine over one pair: a biped's stride
    float sprawl = 0.0f;   // the spine bends from side to side with the steps
    float scuttle = 0.0f;  // three pairs or more: tripods
    // Without (they add up to 1):
    float bounce = 0.0f, slither = 0.0f, inch = 0.0f;
    // Any body:
    float heavy = 0.0f;    // 0 light and quick .. 1 slow, with clear weight shifts and little air time
    float spring = 0.0f;   // the pushing legs' spring, 0 straight pillars .. about 0.6 a frog's
    float flutter = 0.0f;  // big wings on a light body: they beat with every hop and at a run

    // Measures at size 1, meters:
    float leg = 0.0f;       // the shortest legs' hip above the ground
    float travel = 0.0f;    // how far a planted foot goes under the body while it stays level (the shortest legs')
    float push = 0.0f;      // ...and the legs' that reach farthest: a leaper pushes off with those
    float length = 0.3f;    // the body, rump to skull (legless: with the tail)
    float hopHeight = 0.0f; // how high a full leap lifts it
    float wave = 0.3f;      // legless: what a cycle of winding or inching covers
    float pace = 1.0f;      // how fast such a body is for its size, against others: longer legs and
                            // more spring are quicker, weight is slower (an individual's speed is
                            // its family's by this against the family's typical body)

    Manner manner = Manner::Walk;
    // The share of its going that is leaping (hops with legs, bounces without).
    float leaps() const { return legs > 0 ? hop : bounce; }
};

Locomotion locomotionOf(const Skeleton& skeleton);

// How far a body sinks into its stride, as a share of its legs: it gives them their reach.
inline constexpr float kStrideSink = 0.09f;
// How far a planted foot of this leg can go along the ground under the body.
float footTravel(const SkeletonLimb& leg);
// A leaper's feet are down for this much of that: it pushes off and is gone.
inline constexpr float kLeapReach = 0.6f;

// 0 walking .. 1 running flat out at a ground speed (meters a second), for a body of this
// size: by the speed squared over its leg length (legless: over its body's), so short legs
// break into a run sooner.
float runAt(const Locomotion& m, float speed, float scale = 1.0f);
// The ground speed that is that much of a run (the other way round).
float speedAt(const Locomotion& m, float run, float scale = 1.0f);
// Meters one cycle of its going covers at that speed: steps as long as the pendulum of its
// legs swings (never longer than its feet can stay planted for), leaps as far as a leap of
// its height carries it plus what its pushing legs reach on the ground, a legless body's
// wave.
float strideAt(const Locomotion& m, float speed, float scale = 1.0f);
// How high a leap lifts it at that much of a run, at size 1.
float leapHeight(const Locomotion& m, float run);

}  // namespace rpg
