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
};

CharacterMotion blendMotion(const CharacterMotion& from, const CharacterMotion& to, float t);

// Eases `motion.air` toward the ground state over one tick.
void easeAir(CharacterMotion& motion, bool onGround, float dt);

// The base pose of a humanoid built by buildCharacter: idle breathing, the walk cycle,
// jump and fall, head look, talking, and the secondary sways (ears, tail, wings, cape,
// ponytail). Layers on top (attacks) go through engine::blendPose / addPose afterwards.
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
