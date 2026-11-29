#pragma once

#include <array>
#include <span>

#include "engine/anim/rig.h"
#include "engine/math/mat4.h"
#include "game/character/character_builder.h"

namespace rpg {

// What drives a character's animation, as the simulation leaves it each tick. Blend two
// ticks with blendMotion for rendering.
struct CharacterMotion {
    float walkPhase = 0.0f;      // radians: the walk cycle, advancing with distance
    float walkAmount = 0.0f;     // 0 standing .. 1 full stride
    float speed = 0.0f;          // horizontal m/s (capes, ponytails)
    float air = 0.0f;            // 0 on the ground .. 1 airborne, eased
    float verticalSpeed = 0.0f;  // m/s: rising or falling
    float time = 0.0f;           // seconds, wrapping (idle breathing and sways); offset per character
    float lookYaw = 0.0f;        // head turn relative to the body, radians (+ = to the character's left)
    float lookPitch = 0.0f;      // + = looking down
    float talk = 0.0f;           // 0..1 while talking: gestures and nods
    // How the moving reads (0 by default: a calm walk, as villagers stroll).
    float run = 0.0f;            // 0 walking .. 1 a running gait (the player at its normal pace, villagers hurrying)
    float sprint = 0.0f;         // 0..1 sprinting, on top of the run
    float accel = 0.0f;          // -1..1 speeding up (+) or braking (-), eased: leans into starts, plants on stops
    float turn = 0.0f;           // -1..1 turning left (+) or right, eased: banks into turns
    float takeoff = 0.0f;        // 1 as a jump leaves the ground, falling to 0 over a moment
    float land = 0.0f;           // a landing's strength (0..1, by fall speed), falling to 0 as it recovers
    float ready = 0.0f;          // 0 relaxed .. 1 the combat stance (feet apart, knees bent, guard up)
};

CharacterMotion blendMotion(const CharacterMotion& from, const CharacterMotion& to, float t);

// Eases `motion.air` toward the ground state over one tick.
void easeAir(CharacterMotion& motion, bool onGround, float dt);

// The base pose of a humanoid built by buildCharacter: a relaxed idle (breathing, a slow
// weight shift) or the combat stance, the walk cycle (weight shifting over the standing
// foot, hip sway and drop, knees bending through the passing pose, the hips dipping as the
// stride opens so the feet stay planted, arms swinging with a little lag, shoulders
// against hips, a soft head bob), blending by speed into a run (lean, pumping arms, more
// twist, a bounce with a flight phase and squash and stretch) and a sprint; leaning into
// starts, planting on stops and banking into turns; the jump (a quick crouch, the stretch
// of the takeoff, a tuck at the apex, reaching down while falling) and the landing squash;
// head look, talking, and the secondary sways (ears, tail, wings, cape, ponytail). Layers
// on top (attacks) go through engine::blendPose / addPose afterwards.
void animateCharacter(const CharacterShape& shape, const engine::Rig& rig, const CharacterMotion& motion,
                      engine::Pose& pose);

// Bone transforms and skinning matrices of a pose, sized for the shaders.
using BoneMatrices = std::array<engine::Mat4, kMaxCharacterBones>;
void poseMatrices(const engine::Rig& rig, const engine::Pose& pose, BoneMatrices& transforms, BoneMatrices& skin);

// Masks for layering attacks and gestures over the base pose: the right arm, both arms,
// and the arms with the torso and head (a two-handed swing).
engine::BoneMask rightArmMask(const engine::Rig& rig, const HumanoidBones& bones);
engine::BoneMask upperBodyMask(const engine::Rig& rig, const HumanoidBones& bones);

}  // namespace rpg
