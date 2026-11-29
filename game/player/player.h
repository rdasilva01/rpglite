#pragma once

#include <cstdint>
#include <functional>

#include "engine/math/vec.h"
#include "game/world/collision.h"

namespace rpg {

// Ground height at (x, z). In the game this is terrainHeight with the world seed;
// tests pass simple synthetic shapes.
using GroundFn = std::function<float(float x, float z)>;

struct PlayerTuning {
    float walkSpeed = 5.0f;     // m/s: the base pace (the player's run with Shift; villagers and creatures scale it)
    float sprintSpeed = 9.0f;   // a sprint (scripts and tests: the player's keys no longer sprint)
    float walkPace = 3.0f;      // m/s: the player's walk (W alone), a brisk one
    // The player's walk keeps a foot on the ground: its strides are held to this many leg
    // lengths (strideLeg), so a brisk walk takes quick steps instead of turning into a jog.
    float walkStrideLegs = 2.4f;
    float strideCap = 0.0f;     // > 0: strides never longer than this (meters; set while walking)
    float groundAccel = 45.0f;  // m/s^2 toward the wanted velocity
    float airAccel = 12.0f;     // less control mid-air
    float gravity = 25.0f;      // snappier than real gravity
    float jumpSpeed = 8.5f;     // ~1.4 m jump
    float maxSlope = 1.19f;     // rise per meter: tan(50 deg); steeper is a wall
    float maxWadeDepth = 1.0f;  // can walk into water this deep, no deeper
    float turnSpeed = 12.0f;    // rad/s the body turns toward its movement
    float strideLength = 1.7f;  // meters per full walk cycle
    float sprintStride = 0.0f;  // ...at sprint speed, longer strides (0: always strideLength)
    // > 0: the stride follows the speed for legs this long (strideFor) instead, so planted
    // feet keep up with the ground (characters).
    float strideLeg = 0.0f;
    float fullStrideSpeed = 0.0f;  // > 0: walkAmount reaches 1 at this speed (0: walkSpeed)
    float radius = 0.3f;        // collision circle around the feet
    float height = 1.45f;       // collision height (the game passes the race's height)
};

// Meters per walk cycle (a step of each foot) for legs `legLength` long (hip joint to
// sole) at `speed` m/s: longer strides as the pace rises and the cadence settles, scaled
// like a pendulum (a short leg takes quicker steps). A 0.36 m chibi leg strolls at 1.5 m/s
// with 0.65 m strides (4.6 steps a second), runs at 5 m/s with 1.7 m ones and sprints at
// 9 m/s with 2.4 m ones (faster than a run, the steps quicken more than they lengthen).
float strideFor(float speed, float legLength);

// One tick of intent, already read from the keyboard.
struct PlayerInput {
    float forward = 0.0f;  // -1..1 (W/S)
    float right = 0.0f;    // -1..1 (D/A)
    bool sprint = false;
    bool jump = false;     // pressed this tick
    // Actions (dashes, lunges, knockback): keep the horizontal velocity as it is instead of
    // easing it toward the input, and don't turn the body toward its travel (the caller
    // turns it).
    bool keepVelocity = false;
    bool keepFacing = false;
};

struct PlayerState {
    engine::Vec3 position;  // feet
    engine::Vec3 velocity;
    float facing = 0.0f;      // yaw in radians; 0 faces -Z, like the cameras
    float walkPhase = 0.0f;   // walk cycle angle, advances with ground speed
    float walkAmount = 0.0f;  // 0 standing .. 1 full stride, eased
    float stride = 1.7f;      // meters the walk cycle covers right now (one step of each foot)
    bool onGround = true;
};

// One fixed-timestep tick. Movement is relative to the camera's yaw. After the
// horizontal move the player is pushed out of the colliders `colliders` returns (none if
// it's empty), keeping only the velocity along them, so it slides around trunks and along
// walls.
void stepPlayer(PlayerState& state, const PlayerInput& input, float cameraYaw, float dt, const GroundFn& ground,
                const ColliderQuery& colliders = {}, const PlayerTuning& tuning = {});

// Render-time blend between two ticks (facing takes the short way round).
PlayerState blendPlayer(const PlayerState& from, const PlayerState& to, float t);

// Deterministic spawn: the first dry land found spiraling out from the origin.
engine::Vec3 findSpawn(const GroundFn& ground);

// Shortest signed angle from `from` to `to`, in (-pi, pi].
float angleDelta(float from, float to);

}  // namespace rpg
