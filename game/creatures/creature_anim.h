#pragma once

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
};

CreatureMotion blendCreatureMotion(const CreatureMotion& from, const CreatureMotion& to, float t);

// The pose of a creature built by buildCreature, by body plan and gait: breathing and
// idle flicks, trot/gallop (diagonal leg pairs, then pairs together), hops with stretched
// hind legs, a waddle, a squash-and-stretch bounce; grazing or pecking, looking, the
// attack wind-up and strike, the hit recoil, and death (falling over, or a splat).
// Pure.
void animateCreature(const CreatureShape& shape, const engine::Rig& rig, const CreatureMotion& motion,
                     engine::Pose& pose);

// The model's world matrix: feet at `position`, facing `yaw` (0 faces -Z), scaled by the
// individual's size.
engine::Mat4 creatureWorld(engine::Vec3 position, float yaw, float scale);

}  // namespace rpg
