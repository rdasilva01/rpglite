#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <span>

#include "engine/anim/rig.h"
#include "engine/math/mat4.h"
#include "engine/math/vec.h"
#include "game/character/character_builder.h"
#include "game/player/player.h"

namespace rpg {

// What drives a character's animation, as the simulation leaves it each tick. Blend two
// ticks with blendMotion for rendering.
struct CharacterMotion {
    float walkPhase = 0.0f;      // radians: the walk cycle, advancing with distance
    float walkAmount = 0.0f;     // 0 standing .. 1 full stride
    float stride = 0.0f;         // meters one walk cycle covers (0: strideFor(speed, the hip height))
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
    // The face (face.h): blinks and chatter come from `time` and this seed, so characters
    // don't blink in lockstep; the rest are moods the driver eases.
    std::uint32_t faceSeed = 0;
    float speak = 0.0f;     // 0..1 the mouth chatters: saying a line
    float frown = 0.0f;     // 0..1 the brows down: determined, in a fight
    float wince = 0.0f;     // 0..1 just hurt: the eyes squeezed shut
    float knockout = 0.0f;  // over 0.5: X eyes (defeated)
};

CharacterMotion blendMotion(const CharacterMotion& from, const CharacterMotion& to, float t);

// How far into a stride a motion is (0 standing .. 1 striding: slow steps aren't
// shuffles), and how far its arms are into the run's sweep back (0 walking .. 1 running).
float strideShare(const CharacterMotion& motion);
float armTrail(const CharacterMotion& motion);

// Where animateCharacter holds an arm on average in a motion (the walk's swing and the
// run's flutter taken out): its upper arm's rotation and its elbow's bend. Held items are
// steadied about it.
struct ArmRest {
    engine::Vec3 upper;
    float elbow = 0.0f;
};
ArmRest armRest(const CharacterMotion& motion, bool left);

// Eases `motion.air` toward the ground state over one tick.
void easeAir(CharacterMotion& motion, bool onGround, float dt);

// The ground under a character, for planting its feet: the height at a point of its
// model space (x right, z back, the feet at the origin) relative to its feet. Empty: flat.
using FootGround = std::function<float(float x, float z)>;
// The ground under a character standing at `position` facing `yaw`, from the world's.
FootGround footGround(const GroundFn& ground, engine::Vec3 position, float yaw);

// Where a pose put the feet, in model space (left, right): the ankles and the feet's
// frames, and how much weight each carries (1 planted .. 0 swinging).
struct FeetPlacement {
    std::array<engine::Vec3, 2> ankle;
    std::array<engine::Mat4, 2> frame;
    std::array<float, 2> planted{1.0f, 1.0f};
};

// The base pose of a humanoid built by buildCharacter. The legs are placed by where the
// feet go (two-bone IK per leg, the knees forward): a relaxed idle (breathing, a slow
// weight shift onto one foot), the combat stance, or the walk cycle around its classic
// poses (contact, down, passing, up): each foot planted for its stance, moving back at
// exactly the ground's speed (motion.stride per cycle) so it doesn't slide, rolling from
// the heel onto the ball and off the toes, then swinging forward lifted, leaving and
// landing with the ground's speed; the pelvis as high as the planted legs reach (a smooth
// limit: the bob comes from the stride and never kinks), twisting with the legs, tilting
// over the standing foot; the spine counter-twisting and bending a little, the head
// steadied; the arms held a little out, swinging against the legs with a lag and bent
// elbows that follow through. It blends by speed into a run (a clear lean, the arms
// straightened and swept back behind the body, high knees and heel kicks, a flight
// phase, squash and stretch) and a sprint; leans into starts, plants on stops and
// banks into turns; the jump (a crouch, the stretch of the takeoff, a tuck at the apex,
// reaching down falling) and the landing; head look, talking, and the secondary sways
// (ears, tail, wings, cape, ponytail), each a beat behind, and the face (blinks, talk,
// moods: poseFace). `ground` puts the feet on slopes and steps. `feet` (optional) receives where the feet went. Layers on top
// (attacks) go through engine::blendPose / addPose, then keepFeet.
void animateCharacter(const CharacterShape& shape, const engine::Rig& rig, const CharacterMotion& motion,
                      engine::Pose& pose, const FootGround& ground = {}, FeetPlacement* feet = nullptr);

// Where a pose puts the feet (forward kinematics).
FeetPlacement feetOf(const CharacterShape& shape, const engine::Rig& rig, const engine::Pose& pose);

// After layers moved the hips (an attack's crouch, lunge or twist): re-solves each leg so
// its foot stays where `feet` has it, turned with the pelvis's yaw from `base` (so spins
// carry the feet), blended by `keep` per leg (0: leave the layered leg, 1: plant it). A
// layered leg (keep < 1) never sinks below the ground (model y = 0).
void keepFeet(const CharacterShape& shape, const engine::Rig& rig, const engine::Pose& base, const FeetPlacement& feet,
              engine::Pose& pose, std::array<float, 2> keep);

// Bone transforms and skinning matrices of a pose, sized for the shaders.
using BoneMatrices = std::array<engine::Mat4, kMaxCharacterBones>;
void poseMatrices(const engine::Rig& rig, const engine::Pose& pose, BoneMatrices& transforms, BoneMatrices& skin);

// Masks for layering attacks and gestures over the base pose: the right arm (with the
// forearm), both arms, and the arms with the torso and head (a two-handed swing).
engine::BoneMask rightArmMask(const engine::Rig& rig, const HumanoidBones& bones);
engine::BoneMask upperBodyMask(const engine::Rig& rig, const HumanoidBones& bones);

}  // namespace rpg
