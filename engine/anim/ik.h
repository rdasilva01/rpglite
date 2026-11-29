#pragma once

#include "engine/math/mat4.h"
#include "engine/math/vec.h"

namespace engine {

// --- rotations as frames -------------------------------------------------------------------

// The rotation whose columns are the axes x, y and z (orthonormal, right-handed).
Mat4 basis(Vec3 x, Vec3 y, Vec3 z);
// The rotation part of a matrix, transposed (its inverse, for a pure rotation).
Mat4 transposedRotation(const Mat4& m);
// Euler angles (eulerRotation's: X first, then Y, then Z) of a rotation matrix's 3x3 part,
// so eulerRotation(eulerFromRotation(r)) == r. At y = +-90 degrees (gimbal lock) x is 0.
Vec3 eulerFromRotation(const Mat4& r);
// The rotation `t` of the way from `from` to `to` (0: from, 1: to), the shortest way round
// (spherical interpolation). Only the 3x3 parts count; the result has no translation.
Mat4 slerpRotation(const Mat4& from, const Mat4& to, float t);

// --- two-bone inverse kinematics -----------------------------------------------------------

struct TwoBoneIk {
    Vec3 upper;    // Euler rotation of the upper bone (thigh, upper arm), in the parent's frame
    Vec3 lower;    // of the lower bone (shin, forearm) in the upper's frame: a bend about X
    Vec3 joint;    // where the middle joint (knee, elbow) ends up, in the parent's frame
    Vec3 end;      // where the end (ankle, wrist) ends up: the target, or as near as it reaches
    bool reached = true;
};

// A limb of two bones that hangs straight down (-Y) at rest: from `root` (its pivot,
// in the parent bone's frame) `upperLength` down to the middle joint, then `lowerLength`
// on to the end. Returns the rotations that put the end on `target`, or stretch the limb
// toward it when it's out of reach (`reached` false). The middle joint points toward
// `pole` (a direction in the parent's frame: forward for knees, back for elbows), and the
// lower bone swings forward (-Z of the upper bone, elbows: `bendsForward`) or back (+Z,
// knees). The limb never straightens past `maxReach` of its full length, and eases into
// it from 98% of that on (the end falls a little short there), so the joint doesn't snap
// at full extension. Pure.
TwoBoneIk solveTwoBone(Vec3 root, Vec3 target, float upperLength, float lowerLength, Vec3 pole, bool bendsForward,
                       float maxReach = 0.999f);

}  // namespace engine
