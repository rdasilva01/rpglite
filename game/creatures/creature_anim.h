#pragma once

#include <array>

#include "engine/anim/rig.h"
#include "engine/math/mat4.h"
#include "game/creatures/creature_builder.h"

namespace rpg {

// What drives a creature's animation, as the simulation leaves it each tick. Blend two
// ticks with blendCreatureMotion for rendering.
struct CreatureMotion {
    float walkPhase = 0.0f;      // radians: the gait cycle, advancing with distance
    float walkAmount = 0.0f;     // 0 standing .. 1 full stride
    float run = 0.0f;            // 0 walking .. 1 running flat out (trot -> gallop)
    float air = 0.0f;            // 0 on the ground .. 1 airborne (knocked back)
    float time = 0.0f;           // seconds, wrapping: breathing, flicks, wags; offset per creature
    float graze = 0.0f;          // 0..1 head down: grazing, pecking, sniffing
    float alert = 0.0f;          // 0..1 head up, ears pricked
    float lookYaw = 0.0f;        // head turn relative to the body (+ = to its left)
    float windup = 0.0f;         // 0..1 gathering for a strike
    float strike = 0.0f;         // 0..1 the lunge
    float hurt = 0.0f;           // 0..1 the recoil from a hit, fading
    float dead = 0.0f;           // 0..1 fallen over (blobs: splatted)
    float deadSide = 1.0f;       // the side it falls to (+1 / -1)
    float swim = 0.0f;           // 0..1 floating on water: paddling instead of walking
    float stride = 0.0f;         // meters the cycle covers now, at size 1 (strideAt; 0: what its run takes),
                                 // so planted feet move back exactly as fast as the body goes
    float pep = 1.0f;            // its Pep gene: calm .. bouncy
    float bend = 0.0f;           // -1..1: how hard its path turns (+ = to its left), for a winding body,
                                 // which lies along the path it came by: 1 a quarter turn over its length
    float roar = 0.0f;           // 0..1 a roar: the head high and forward, the jaws wide, the chest out, wings up
                                 // and spread (nothing in the simulation roars yet: the Creatures view holds it)
};

// A winding body's line (a legless one that slithers): where each of its joints lies, from
// the tail's tip (0) to the skull (count - 1), in model space at size 1; `rump` is the
// spine's first joint. The line is a wave that stays where it is on the ground while the
// body goes along it (one wave to a cycle, so `walkPhase` moves it back along the body
// exactly as fast as the body goes forward), bent with the path (`bend`). Lying still it
// rests in the same wave, held, its curves deeper (a lazy S); wary, and gathering to strike,
// it draws them tighter; and striking it straightens out of them, its tail's tip staying
// where it was, so the front of it shoots forward by all the slack the curves held.
// animateCreature turns every bone along it; tests measure the track with it.
inline constexpr int kMaxWindingJoints = kMaxSpineBones + kMaxTailBones + 2;
inline constexpr float kWindWidth = 0.1f;  // the wave's half width going along, in waves
inline constexpr float kWindRest = 0.16f;  // ...and lying still
inline constexpr float kWindHead = 0.45f;  // how much of it the head swings by
struct WindingLine {
    int count = 0, rump = 0;
    std::array<float, kMaxWindingJoints> x{}, z{};
};
WindingLine windingLine(const CreatureShape& shape, const engine::Rig& rig, const CreatureMotion& motion, float wind = 1.0f);

CreatureMotion blendCreatureMotion(const CreatureMotion& from, const CreatureMotion& to, float t);

// The pose of a creature built by buildCreature, over whatever skeleton it has. Nothing is
// keyed per kind of body, and how it goes is no setting: it follows from the body
// (shape.move, locomotion.h), in shares that blend. The legs' feet follow steps on the
// ground and the legs reach for them (two-bone IK on the first two segments; a third, the
// foot of a leg that stands on its toes, is placed); a planted foot moves back exactly as
// fast as the body goes, for the share of the cycle its leg reaches, so feet don't slide.
// Who steps with whom follows from how many pairs there are and their order: two legs
// alternate (short ones under a wide body roll it from foot to foot: a waddle), four trot
// in diagonal pairs and gallop front pair then hind pair, six go in tripods; sprung hind
// legs push off together and it leaves the ground, crouching before each leap; legs out at
// its sides bend the spine with each step. Without legs a long body winds, a wave running
// down the spine and the tail, a short round one bounces, squashing and stretching, and one
// in between inches along. A heavy body shifts its weight and hardly leaves the ground; a
// light one bounds. The neck bends down to graze (as far as the nose needs to reach the
// ground), the head looks, tails wag, ears flick, wings (folded along the body) shiver,
// open and beat, arms swing; wind-up, lunge, hit recoil and death (falling onto its side,
// or a splat) go on top, the feet staying planted through all of it. Pure.
void animateCreature(const CreatureShape& shape, const engine::Rig& rig, const CreatureMotion& motion,
                     engine::Pose& pose);

// The model's world matrix: feet at `position`, facing `yaw` (0 faces -Z), scaled by the
// individual's size.
engine::Mat4 creatureWorld(engine::Vec3 position, float yaw, float scale);

// A creature's blob shadow at size 1, as blobShadow takes it: an ellipse under the whole
// body, nose to tail (a disc would leave a long body's ends without one). `center`: how far
// its middle lies from the model's origin, along the model's z.
struct CreatureShadow {
    float halfWidth = 0.0f, halfLength = 0.0f, center = 0.0f;
    float aside = 0.0f;  // how far its middle lies to the side (the model's x), and
    float turn = 0.0f;   // how far it is turned from the body's facing: a winding body's only
};
CreatureShadow creatureShadow(const CreatureShape& shape);
// The same as the creature is posed, into `out`; returns how many pieces it is in. A winding
// body's lies under the line it lies in: one ellipse from its tail's tip to its head while
// it is about straight, more of them end to end the more it winds, each under its own
// stretch of the body (one ellipse under an S is a puddle the body lies along the edge of).
inline constexpr int kMaxCreatureShadows = 4;
int creatureShadows(const CreatureShape& shape, const engine::Rig& rig, const CreatureMotion& motion,
                    std::array<CreatureShadow, kMaxCreatureShadows>& out);
// How far behind itself a creature's ink line is drawn (CharacterInstance::inkBack), meters:
// kCreatureInkBack, and less for a body that lies low (a snake, a lizard), at its size
// `scale`. Seen from above, what is behind such a body's near edge is the ground it lies on,
// and a line pushed further back than that would sink into it: the line stays within
// kInkBackLow of how high that edge is (its belly's clearance and kInkBackEdge of its
// thinnest section's half width: where a round body's outline is, looked down on steeply).
inline constexpr float kCreatureInkBack = 0.04f;
inline constexpr float kInkBackLow = 0.5f, kInkBackEdge = 0.4f;
float creatureInkBack(const CreatureShape& shape, float scale);

}  // namespace rpg
